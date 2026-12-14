"""Float net -> the engine's quantized net file, and the exact integer
reference the C++ must equal (DESIGN.md, "Quantization"; the file layout is
engine/src/nnue.h's). numpy only: CI tests it without torch.

    W1, b1, accumulator: int16 at QA = 255
    w2: int16 at QB = 64; b2: int32 at QA * QB
    centipawns = output * 400 / (QA * QB), truncated toward zero

Refuses a net that could overflow: every accumulator lane's worst case
(|b1| plus its 32 largest |W1|) must fit int16, and 2 * 256 * QA * max|w2|
plus |b2| must fit int32.
"""
from __future__ import annotations

import hashlib
import struct

import numpy as np

INPUTS, HIDDEN, QA, QB, SCALE = 768, 256, 255, 64, 400
MAGIC = b"PLYNNUE1"
VERSION = 1
MAX_PIECES = 32
FILE_BYTES = 8 + 6 * 4 + (INPUTS * HIDDEN + HIDDEN + 2 * HIDDEN) * 2 + 4


class Quantized:
    def __init__(self, w1, b1, w2, b2):
        self.w1 = np.asarray(w1, np.int16)   # (768, 256)
        self.b1 = np.asarray(b1, np.int16)   # (256,)
        self.w2 = np.asarray(w2, np.int16)   # (512,)
        self.b2 = int(b2)


def quantize(w1, b1, w2, b2) -> Quantized:
    """Float weights (W1 as (768, 256): row f is feature f) -> integers,
    with the overflow checks."""
    w1 = np.asarray(w1, np.float64)
    b1 = np.asarray(b1, np.float64)
    w2 = np.asarray(w2, np.float64)
    assert w1.shape == (INPUTS, HIDDEN) and b1.shape == (HIDDEN,) and w2.shape == (2 * HIDDEN,)
    q1 = np.round(w1 * QA)
    qb1 = np.round(b1 * QA)
    q2 = np.round(w2 * QB)
    qb2 = round(float(b2) * QA * QB)
    for name, arr in (("W1", q1), ("b1", qb1), ("w2", q2)):
        if np.abs(arr).max() > 32767:
            raise ValueError(f"{name} doesn't fit int16 at its scale (max {np.abs(arr).max():.0f})")
    worst = np.abs(qb1) + np.sort(np.abs(q1), axis=0)[-MAX_PIECES:].sum(axis=0)
    if worst.max() > 32767:
        raise ValueError(f"an accumulator lane could reach {worst.max():.0f}: over int16")
    out_worst = 2 * HIDDEN * QA * np.abs(q2).max() + abs(qb2)
    if out_worst > 2**31 - 1:
        raise ValueError(f"the output could reach {out_worst:.0f}: over int32")
    return Quantized(q1, qb1, q2, qb2)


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
    feature-index arrays padded with 768 (dataset.PAD)."""
    w1 = np.vstack([q.w1.astype(np.int64), np.zeros((1, HIDDEN), np.int64)])  # PAD row
    b1 = q.b1.astype(np.int64)
    w2 = q.w2.astype(np.int64)
    out = np.empty(len(stm), np.int64)
    for i in range(0, len(stm), 4096):
        a_us = b1 + w1[stm[i:i + 4096].astype(np.int64)].sum(axis=1)
        a_them = b1 + w1[nstm[i:i + 4096].astype(np.int64)].sum(axis=1)
        out[i:i + 4096] = (np.clip(a_us, 0, QA) @ w2[:HIDDEN] + np.clip(a_them, 0, QA) @ w2[HIDDEN:]
                           + q.b2)
    return out


def to_centipawns(raw: np.ndarray) -> np.ndarray:
    """raw * 400 / (QA * QB), truncated toward zero like C++."""
    x = np.asarray(raw, np.int64) * SCALE
    return np.sign(x) * (np.abs(x) // (QA * QB))
