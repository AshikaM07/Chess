"""Float net -> the engine's quantized net file, and the exact integer
reference the C++ must equal (DESIGN.md, "Quantization"; the file layout is
engine/src/nnue.h's). numpy only: CI tests it without torch.

    W1, b1, accumulator: int16 at QA = 255
    w2: int16 at QB = 256 (64 at first: too coarse, DESIGN.md); b2: int32 at QA * QB
    centipawns = output * 400 / (QA * QB), truncated toward zero

Fails (raises; never wraps or saturates) when a scaled weight or bias
doesn't fit its integer type, when an accumulator lane's worst case (|b1|
plus its 32 largest |W1|) could leave int16, or when the output's worst
case (QA x sum |w2| + |b2|) could leave int32. Every export reports the
margins: how far each is from its limit.
"""
from __future__ import annotations

import hashlib
import os
import struct

import numpy as np

FEATURES, QA, QB, SCALE = 768, 255, 256, 400
# King buckets (experiment 3, DESIGN.md): 1 for every shipped net; 4 only
# for the experiment, set for the whole pipeline like PLY_NNUE_HIDDEN and
# matching CMake's option of the same name. Each perspective's 768 features
# are repeated per bucket of its own king's square.
BUCKETS = int(os.environ.get("PLY_NNUE_BUCKETS", "1"))
assert BUCKETS in (1, 4), f"PLY_NNUE_BUCKETS={BUCKETS}: 1 or 4"
INPUTS = FEATURES * BUCKETS
PAD = FEATURES  # dataset.PAD: the cached feature arrays' padding
# The bucket of the perspective's own king, by its square already mirrored
# for Black (as the features are): rank 1 files a-d = 0, rank 1 files e-h
# = 1, ranks 2-3 = 2, ranks 4-8 = 3. engine/src/nnue.h, kingBucket.
BUCKET_OF = np.array([(0 if s % 8 < 4 else 1) if s < 8 else (2 if s < 24 else 3) for s in range(64)])
OWN_KING = 5 * 64  # "our king" features: OWN_KING + square
# 256 for every shipped net. The hidden-size experiment (DESIGN.md,
# "Experiments") sets PLY_NNUE_HIDDEN=128 or 512 for the whole pipeline
# (train, export, compare, sanity, calibrate), matching CMake's option of
# the same name for the engine tools it runs.
HIDDEN = int(os.environ.get("PLY_NNUE_HIDDEN", "256"))
assert HIDDEN >= 16 and HIDDEN % 16 == 0, f"PLY_NNUE_HIDDEN={HIDDEN}: a multiple of 16"
MAGIC = b"PLYNNUE1"
VERSION = 1 if BUCKETS == 1 else 2
MAX_PIECES = 32
FILE_BYTES = 8 + 6 * 4 + (INPUTS * HIDDEN + HIDDEN + 2 * HIDDEN) * 2 + 4
INT16 = (-32768, 32767)
INT32 = (-2**31, 2**31 - 1)


def bucketize(feat) -> np.ndarray:
    """Cached 768-space feature indices (N, 32), padded with PAD -> this
    pipeline's input indices: each row's features moved into the block of
    its own king's bucket, padding -> INPUTS (the zero row). A row with no
    own-king feature (only in synthetic tests) is bucket 0."""
    f = np.asarray(feat).astype(np.int64)
    if BUCKETS == 1:
        return np.where(f == PAD, INPUTS, f)
    king = (f >= OWN_KING) & (f < OWN_KING + 64)
    ksq = np.where(king, f - OWN_KING, 0).max(axis=1)
    return np.where(f == PAD, INPUTS, f + BUCKET_OF[ksq][:, None] * FEATURES)


class Quantized:
    def __init__(self, w1, b1, w2, b2, margins=None):
        self.w1 = np.asarray(w1, np.int16)   # (INPUTS, HIDDEN)
        self.b1 = np.asarray(b1, np.int16)   # (256,)
        self.w2 = np.asarray(w2, np.int16)   # (512,)
        self.b2 = int(b2)
        self.margins = margins or {}


def _margin(name, worst, limit):
    """{worst, limit, headroom}: headroom = limit / worst (inf if worst is 0)."""
    worst = float(worst)
    return {"worst": worst, "limit": float(limit),
            "headroom": round(limit / worst, 2) if worst else float("inf")}


def quantize(w1, b1, w2, b2) -> Quantized:
    """Float weights (W1 as (INPUTS, HIDDEN): row f is input f) -> integers.
    Raises ValueError rather than produce a net that could overflow."""
    w1 = np.asarray(w1, np.float64)
    b1 = np.asarray(b1, np.float64)
    w2 = np.asarray(w2, np.float64)
    b2 = float(b2)
    assert w1.shape == (INPUTS, HIDDEN) and b1.shape == (HIDDEN,) and w2.shape == (2 * HIDDEN,)
    for name, arr in (("W1", w1), ("b1", b1), ("w2", w2), ("b2", np.array([b2]))):
        if not np.isfinite(arr).all():
            raise ValueError(f"{name} has NaN or infinite values")
    q1, qb1, q2 = np.round(w1 * QA), np.round(b1 * QA), np.round(w2 * QB)
    qb2 = float(np.round(b2 * QA * QB))
    margins = {}
    for name, arr, (lo, hi) in (("W1", q1, INT16), ("b1", qb1, INT16), ("w2", q2, INT16),
                                ("b2", np.array([qb2]), INT32)):
        if arr.min() < lo or arr.max() > hi:
            raise ValueError(f"{name} doesn't fit its integer type at its scale "
                             f"(range {arr.min():.0f}..{arr.max():.0f}, allowed {lo}..{hi})")
        margins[name] = _margin(name, np.abs(arr).max(), hi)
    acc_worst = (np.abs(qb1) + np.sort(np.abs(q1), axis=0)[-MAX_PIECES:].sum(axis=0)).max()
    if acc_worst > INT16[1]:
        raise ValueError(f"an accumulator lane could reach {acc_worst:.0f}: over int16")
    margins["accumulator"] = _margin("accumulator", acc_worst, INT16[1])
    out_worst = QA * np.abs(q2).sum() + abs(qb2)
    if out_worst > INT32[1]:
        raise ValueError(f"the output could reach {out_worst:.0f}: over int32")
    margins["output"] = _margin("output", out_worst, INT32[1])
    return Quantized(q1, qb1, q2, int(qb2), margins)


def format_margins(margins) -> str:
    return "\n".join(f"  {k:<12} worst {v['worst']:>14,.0f} of {v['limit']:>14,.0f}  "
                     f"(headroom x{v['headroom']})" for k, v in margins.items())


def to_bytes(q: Quantized) -> bytes:
    head = MAGIC + struct.pack("<6I", VERSION, INPUTS, HIDDEN, QA, QB, SCALE)
    body = (q.w1.astype("<i2").tobytes() + q.b1.astype("<i2").tobytes() +
            q.w2.astype("<i2").tobytes() + struct.pack("<i", q.b2))
    data = head + body
    assert len(data) == FILE_BYTES
    return data


def sha8(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()[:8]


def read(data: bytes) -> Quantized:
    assert len(data) == FILE_BYTES and data[:8] == MAGIC
    assert struct.unpack_from("<6I", data, 8) == (VERSION, INPUTS, HIDDEN, QA, QB, SCALE)
    o = 32
    w1 = np.frombuffer(data, "<i2", INPUTS * HIDDEN, o).reshape(INPUTS, HIDDEN); o += INPUTS * HIDDEN * 2
    b1 = np.frombuffer(data, "<i2", HIDDEN, o); o += HIDDEN * 2
    w2 = np.frombuffer(data, "<i2", 2 * HIDDEN, o); o += 4 * HIDDEN
    (b2,) = struct.unpack_from("<i", data, o)
    return Quantized(w1, b1, w2, b2)


def reference_raw(q: Quantized, stm: np.ndarray, nstm: np.ndarray) -> np.ndarray:
    """The exact integer output (scale QA * QB, side to move's view) for
    cached feature-index arrays padded with 768 (dataset.PAD); bucketed here."""
    w1 = np.vstack([q.w1.astype(np.int64), np.zeros((1, HIDDEN), np.int64)])  # PAD row
    b1 = q.b1.astype(np.int64)
    w2 = q.w2.astype(np.int64)
    out = np.empty(len(stm), np.int64)
    for i in range(0, len(stm), 4096):
        a_us = b1 + w1[bucketize(stm[i:i + 4096])].sum(axis=1)
        a_them = b1 + w1[bucketize(nstm[i:i + 4096])].sum(axis=1)
        out[i:i + 4096] = (np.clip(a_us, 0, QA) @ w2[:HIDDEN] + np.clip(a_them, 0, QA) @ w2[HIDDEN:]
                           + q.b2)
    return out


def to_centipawns(raw: np.ndarray) -> np.ndarray:
    """raw * 400 / (QA * QB), truncated toward zero like C++."""
    x = np.asarray(raw, np.int64) * SCALE
    return np.sign(x) * (np.abs(x) // (QA * QB))
