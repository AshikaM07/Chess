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
import json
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
    rank = np.cumsum(occ, axis=1, dtype=np.int8) - 1  # int8: at most 32 pieces
    piece = np.take_along_axis(nib, np.clip(rank, 0, 31), axis=1)
    return occ, np.where(occ, piece, 12).astype(np.int8)


CHUNK = 500_000  # records at a time: bounds the memory of the (N, 64) arrays


def features(recs: np.ndarray):
    """stm and nstm (N, 32) int16 feature indices, padded with PAD."""
    stm = np.empty((len(recs), 32), np.int16)
    nstm = np.empty((len(recs), 32), np.int16)
    for i in range(0, len(recs), CHUNK):
        stm[i:i + CHUNK], nstm[i:i + CHUNK] = _features(recs[i:i + CHUNK])
    return stm, nstm


def _features(recs: np.ndarray):
    occ, piece = board_arrays(recs)
    n = len(recs)
    rows, sqs = np.nonzero(occ)
    p = piece[rows, sqs].astype(np.int32)
    colour, ptype = p // 6, p % 6
    slot = (np.cumsum(occ, axis=1, dtype=np.int8) - 1)[rows, sqs]
    white_view = np.full((n, 32), PAD, np.int16)
    black_view = np.full((n, 32), PAD, np.int16)
    white_view[rows, slot] = (colour * 6 + ptype) * 64 + sqs
    black_view[rows, slot] = ((1 - colour) * 6 + ptype) * 64 + (sqs ^ 56)
    black = packed.black_to_move(recs)[:, None]
    return np.where(black, black_view, white_view), np.where(black, white_view, black_view)


def dedup_keys(recs: np.ndarray) -> np.ndarray:
    """Bytes 0-25 with the en passant byte zeroed when no capture is possible."""
    if len(recs) > CHUNK:
        return np.concatenate([dedup_keys(recs[i:i + CHUNK]) for i in range(0, len(recs), CHUNK)])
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


def game_ids(recs: np.ndarray) -> np.ndarray:
    """A game number for each record, for records in the order datagen wrote
    them (whole games, one after another; some positions may be missing).
    A new game starts where the fullmove number goes down or the number of
    pieces goes up: neither happens within a game. A missed boundary merges
    two games (the bootstrap's clusters get bigger: more cautious)."""
    if len(recs) == 0:
        return np.zeros(0, np.int64)
    full = recs["fullmove"].astype(np.int64)
    pieces = np.bitwise_count(np.asarray(recs["occ"], np.uint64)).astype(np.int64)
    new = np.r_[True, (full[1:] < full[:-1]) | (pieces[1:] > pieces[:-1])]
    return np.cumsum(new) - 1


def shard_files(run_dir: str) -> list[str]:
    files = sorted(glob.glob(os.path.join(run_dir, "shard_*.bin")))
    return [f for f in files if os.path.exists(f + ".json")]  # complete shards only


def make_split(recs: np.ndarray) -> Split:
    stm, nstm = features(recs)
    score, result = packed.to_side_to_move(recs)
    return Split(recs, stm, nstm, score.astype(np.float32), result.astype(np.float32))


def run_dirs(data_dir: str, data: str) -> list[str]:
    """--data "main" or "main+nnue1": the run directories, in order."""
    return [os.path.join(data_dir, name) for name in data.split("+")]


def cache_path(dirs: list[str], cache_dir: str, val_every: int = 20) -> str:
    """One run: "<run>-<N>shards-val<k>.npz" (as before); several:
    "<a>+<b>-<Na>+<Nb>shards-val<k>.npz"."""
    names = "+".join(os.path.basename(os.path.normpath(d)) for d in dirs)
    counts = "+".join(str(len(shard_files(d))) for d in dirs)
    return os.path.join(cache_dir, f"{names}-{counts}shards-val{val_every}.npz")


def load_run_cached(run_dir, cache_dir: str, val_every: int = 20):
    """load_run, saved once per (runs, complete shards, val_every) in
    cache_dir, so a sweep decodes the data once. run_dir is one directory
    or a list of them (combined runs)."""
    dirs = [run_dir] if isinstance(run_dir, str) else list(run_dir)
    path = cache_path(dirs, cache_dir, val_every)
    if os.path.exists(path):
        z = np.load(path, allow_pickle=False)
        info = json.loads(str(z["info"]))
        sp = [Split(z[f"{k}_records"].view(packed.RECORD).ravel(), z[f"{k}_stm"], z[f"{k}_nstm"],
                    z[f"{k}_score"], z[f"{k}_result"]) for k in ("train", "val")]
        return sp[0], sp[1], info
    tr, va, info = load_run(dirs if len(dirs) > 1 else dirs[0], val_every)
    os.makedirs(cache_dir, exist_ok=True)
    arrays = {"info": np.array(json.dumps(info))}
    for k, sp in (("train", tr), ("val", va)):
        arrays.update({f"{k}_records": np.ascontiguousarray(sp.records).view(np.uint8),
                       f"{k}_stm": sp.stm, f"{k}_nstm": sp.nstm,
                       f"{k}_score": sp.score, f"{k}_result": sp.result})
    tmp = path + ".tmp.npz"
    np.savez(tmp, **arrays)
    os.replace(tmp, path)
    return tr, va, info


def split_files(run_dir: str, val_every: int = 20):
    """(training shards, validation shards) of one run. Validation: shards
    val_every-1, 2*val_every-1, ...; at least the last shard when there
    are fewer."""
    files = shard_files(run_dir)
    if len(files) < 2:
        raise ValueError(f"{run_dir}: need at least 2 complete shards, found {len(files)}")
    val_idx = set(range(val_every - 1, len(files), val_every)) or {len(files) - 1}
    return ([f for i, f in enumerate(files) if i not in val_idx],
            [f for i, f in enumerate(files) if i in val_idx])


def load_run(run_dir, val_every: int = 20):
    """(train, validation, info). run_dir is one directory or a list of
    them: each run is split on its own (split_files), then the training
    shards of all runs are pooled, and so are the validation shards.
    Duplicates are removed across the pool: a validation position that is
    in any run's training is dropped. Shard names in info carry their run's
    name when there are several runs."""
    dirs = [run_dir] if isinstance(run_dir, str) else list(run_dir)
    tr_files, va_files = [], []
    for d in dirs:
        t, v = split_files(d, val_every)
        tr_files += t
        va_files += v

    def label(f):
        return os.path.basename(f) if len(dirs) == 1 else \
            f"{os.path.basename(os.path.dirname(f))}/{os.path.basename(f)}"

    tr = np.concatenate([np.asarray(packed.read(f)) for f in tr_files])
    va = np.concatenate([np.asarray(packed.read(f)) for f in va_files])
    tr_keys, va_keys = dedup_keys(tr), dedup_keys(va)
    tr_idx = first_unique(tr_keys)
    va_idx = first_unique(va_keys, exclude=tr_keys[tr_idx])
    info = {
        "train_shards": [label(f) for f in tr_files],
        "val_shards": [label(f) for f in va_files],
        "train_records": len(tr), "train_kept": int(len(tr_idx)),
        "val_records": len(va), "val_kept": int(len(va_idx)),
        "val_games_recorded": sum(json.load(open(f + ".json"))["games"] for f in va_files),
        "val_games_detected": int(game_ids(va[va_idx]).max() + 1) if len(va_idx) else 0,
    }
    return make_split(tr[tr_idx]), make_split(va[va_idx]), info
