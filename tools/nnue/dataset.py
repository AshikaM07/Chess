"""Training data from a datagen run (DESIGN.md, Phase 4, "Training"):
records -> feature indices, duplicates removed, split by game.

- **Split by game:** a shard holds whole games (datagen writes one game
  after another, a game never spans shards), so validation is every
  `val_every`-th shard: no game is on both sides.
- **Duplicates:** the same position (pieces, side to move, castling rights,
  en passant) is kept once in training and once in validation, and a
  validation position that is also in training is dropped. The en passant
  file only counts when a pawn of the side to move stands next to the
  double-pushed pawn (the record stores it after every double push).
  Pseudo-legal: a pinned pawn still counts as able to capture.
- **Features:** 768 = (us/them x 6 types) x 64 squares, the board mirrored
  (square ^ 56) for Black's perspective, as engine/src/nnue.h's
  featureIndex. Padded to 32 per position with PAD.
"""
from __future__ import annotations

import glob
import os
from dataclasses import dataclass

import numpy as np

import packed

PAD = 768


@dataclass
class Split:
    records: np.ndarray   # the kept records (packed.RECORD)
    stm: np.ndarray       # (N, 32) int16 feature indices, side to move's view
    nstm: np.ndarray      # (N, 32) the other side's view
    score: np.ndarray     # (N,) float32, centipawns, side to move's view
    result: np.ndarray    # (N,) float32, 1 win / 0.5 draw / 0 loss, side to move's


def board_arrays(recs: np.ndarray):
    """(occupied (N, 64) bool, piece (N, 64) int8 with 12 = empty)."""
    n = len(recs)
    occ = np.unpackbits(np.ascontiguousarray(recs["occ"]).view(np.uint8).reshape(n, 8),
                        axis=1, bitorder="little").astype(bool)
    nib = np.empty((n, 32), np.int8)
    nib[:, 0::2] = recs["pieces"] & 0xF
    nib[:, 1::2] = recs["pieces"] >> 4
    rank = np.cumsum(occ, axis=1) - 1
    piece = np.take_along_axis(nib, np.clip(rank, 0, 31), axis=1)
    return occ, np.where(occ, piece, 12).astype(np.int8)


def features(recs: np.ndarray):
    """(white's view, black's view, rank of each square among the pieces)
    -> stm and nstm (N, 32) int16 indices."""
    occ, piece = board_arrays(recs)
    n = len(recs)
    rows, sqs = np.nonzero(occ)
    p = piece[rows, sqs].astype(np.int32)
    colour, ptype = p // 6, p % 6
    slot = (np.cumsum(occ, axis=1) - 1)[rows, sqs]
    white_view = np.full((n, 32), PAD, np.int16)
    black_view = np.full((n, 32), PAD, np.int16)
    white_view[rows, slot] = (colour * 6 + ptype) * 64 + sqs
    black_view[rows, slot] = ((1 - colour) * 6 + ptype) * 64 + (sqs ^ 56)
    black = packed.black_to_move(recs)[:, None]
    return np.where(black, black_view, white_view), np.where(black, white_view, black_view)


def dedup_keys(recs: np.ndarray) -> np.ndarray:
    """Bytes 0-25 with the en passant byte zeroed when no capture is possible."""
    raw = np.ascontiguousarray(recs).view(np.uint8).reshape(len(recs), packed.RECORD_BYTES)[:, :26].copy()
    ep = recs["ep"].astype(np.int32)
    has = ep > 0
    if has.any():
        _, piece = board_arrays(recs)
        black = packed.black_to_move(recs)
        f = ep - 1
        rank_base = np.where(black, 24, 32)      # the capturing pawn's rank: 4th / 5th
        own_pawn = np.where(black, 6, 0)
        possible = np.zeros(len(recs), bool)
        for d in (-1, 1):
            ok = has & (f + d >= 0) & (f + d <= 7)
            sq = np.clip(rank_base + f + d, 0, 63)
            possible |= ok & (piece[np.arange(len(recs)), sq] == own_pawn)
        raw[has & ~possible, 25] = 0
    return np.ascontiguousarray(raw).view(np.dtype((np.void, 26))).ravel()


def first_unique(keys: np.ndarray, exclude: np.ndarray | None = None) -> np.ndarray:
    """Indices of each key's first occurrence, minus keys in `exclude`."""
    _, idx = np.unique(keys, return_index=True)
    idx.sort()
    if exclude is not None and len(exclude):
        idx = idx[~np.isin(keys[idx], exclude)]
    return idx


def shard_files(run_dir: str) -> list[str]:
    files = sorted(glob.glob(os.path.join(run_dir, "shard_*.bin")))
    return [f for f in files if os.path.exists(f + ".json")]  # complete shards only


def make_split(recs: np.ndarray) -> Split:
    stm, nstm = features(recs)
    score, result = packed.to_side_to_move(recs)
    return Split(recs, stm, nstm, score.astype(np.float32), result.astype(np.float32))


def load_run(run_dir: str, val_every: int = 20):
    """(train, validation, info). Validation: shards val_every-1,
    2*val_every-1, ...; at least the last shard when there are fewer."""
    files = shard_files(run_dir)
    if len(files) < 2:
        raise ValueError(f"{run_dir}: need at least 2 complete shards, found {len(files)}")
    val_idx = set(range(val_every - 1, len(files), val_every)) or {len(files) - 1}
    tr_files = [f for i, f in enumerate(files) if i not in val_idx]
    va_files = [f for i, f in enumerate(files) if i in val_idx]
    tr = np.concatenate([np.asarray(packed.read(f)) for f in tr_files])
    va = np.concatenate([np.asarray(packed.read(f)) for f in va_files])
    tr_keys, va_keys = dedup_keys(tr), dedup_keys(va)
    tr_idx = first_unique(tr_keys)
    va_idx = first_unique(va_keys, exclude=tr_keys[tr_idx])
    info = {
        "train_shards": [os.path.basename(f) for f in tr_files],
        "val_shards": [os.path.basename(f) for f in va_files],
        "train_records": len(tr), "train_kept": int(len(tr_idx)),
        "val_records": len(va), "val_kept": int(len(va_idx)),
    }
    return make_split(tr[tr_idx]), make_split(va[va_idx]), info
