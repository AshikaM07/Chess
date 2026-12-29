"""Shuffled training chunks for data too big for the GPU (DESIGN.md, Phase 5;
the full runs: about 60M positions, about 10 GB with legal moves).

    python tools/human/chunks.py build --prep full-2026-10 --out full-2026-10 --chunk 10000000 --seed 1

Reads human_prep's output (chess-data/human/prep/NAME) through memory maps
and writes chess-data/human/chunks/NAME/:
  val.prep, val.legal        every validation position (policy.validation_mask:
                             5% of games by BLAKE2b of the game id), in order
  chunk_NNN.prep, .legal     the training positions under one seeded random
                             permutation, cut into chunks of --chunk
  chunks.json                the seed, the sizes, the source files
Each chunk is loaded on its own (policy.Data), so training holds one chunk
and the validation set on the GPU at a time. Nothing here filters by clock:
the 30 s filter is applied when training, as with --data.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import policy  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
CHESS_DATA = Path(os.environ.get("PLY_DATA", ROOT.parent / "chess-data"))


def _val_pick(ids: np.ndarray, every: int = 20) -> np.ndarray:
    uniq, inv = np.unique(ids, return_inverse=True)
    pick = np.array([int.from_bytes(hashlib.blake2b(int(u).to_bytes(8, "little"), digest_size=8).digest(),
                                    "little") % every == 0 for u in uniq], dtype=bool)
    return pick[inv.ravel()]


def _write(out: Path, name: str, rows: list) -> int:
    """rows: [(prep memmap, legal memmap, legal offsets, row indices sorted)]."""
    n = 0
    with open(out / f"{name}.prep.tmp", "wb") as fp, open(out / f"{name}.legal.tmp", "wb") as fl:
        for prep, legal, offs, idx in rows:
            if len(idx) == 0:
                continue
            fp.write(np.ascontiguousarray(prep[idx]).tobytes())
            counts = prep[idx, 85].astype(np.int64)
            starts = offs[idx]
            sel = np.repeat(starts, counts) + (np.arange(int(counts.sum())) - np.repeat(np.cumsum(counts) - counts, counts))
            fl.write(np.ascontiguousarray(legal[sel]).tobytes())
            n += len(idx)
    os.replace(out / f"{name}.prep.tmp", out / f"{name}.prep")
    os.replace(out / f"{name}.legal.tmp", out / f"{name}.legal")
    return n


def build(prep_root: Path, out: Path, chunk: int, seed: int) -> dict:
    files = sorted(prep_root.glob("b*/shard_*.prep"))
    if not files:
        sys.exit(f"no .prep files under {prep_root}")
    out.mkdir(parents=True, exist_ok=True)
    maps, sizes = [], []
    for p in files:
        prep = np.memmap(p, dtype=np.uint8, mode="r").reshape(-1, policy.PREP)
        legal = np.memmap(p.with_suffix(".legal"), dtype=np.uint16, mode="r")
        counts = prep[:, 85].astype(np.int64)
        if int(counts.sum()) != len(legal):
            sys.exit(f"{p}: legal-move counts don't match")
        maps.append((prep, legal, np.cumsum(counts) - counts))
        sizes.append(len(prep))
    sizes = np.array(sizes)
    first = np.concatenate([[0], np.cumsum(sizes)])
    total = int(first[-1])
    ids = np.concatenate([np.ascontiguousarray(m[0][:, 88:96]).view("<u8").ravel() for m in maps])
    val = _val_pick(ids)
    # Validation: every validation position, in file order.
    vrows = [(m[0], m[1], m[2], np.nonzero(val[first[i]:first[i + 1]])[0]) for i, m in enumerate(maps)]
    n_val = _write(out, "val", vrows)
    # Training: one seeded permutation of the rest, cut into chunks; inside a
    # chunk rows are read file by file (sorted) and shuffled again at load.
    train = np.nonzero(~val)[0]
    rng = np.random.default_rng(seed)
    perm = train[rng.permutation(len(train))]
    n_chunks = max(1, -(-len(perm) // chunk))
    written = []
    for c in range(n_chunks):
        part = np.sort(perm[c * chunk:(c + 1) * chunk])
        f = np.searchsorted(first, part, side="right") - 1
        rows = [(maps[i][0], maps[i][1], maps[i][2], part[f == i] - first[i]) for i in np.unique(f)]
        written.append(_write(out, f"chunk_{c:03d}", rows))
    info = {"source": str(prep_root), "files": [str(p) for p in files], "positions": total, "val": n_val,
            "train": int(sum(written)), "chunks": written, "chunk": chunk, "seed": seed,
            "val_rule": "BLAKE2b(game id)[:8] % 20 == 0"}
    (out / "chunks.json").write_text(json.dumps(info, indent=1))
    return info


def load_part(path_prep: Path, device) -> policy.Data:
    rec = np.fromfile(path_prep, dtype=np.uint8).reshape(-1, policy.PREP)
    leg = np.fromfile(path_prep.with_suffix(".legal"), dtype=np.uint16)
    prep = torch.from_numpy(rec)
    counts = prep[:, 85].long()
    if int(counts.sum()) != len(leg):
        raise ValueError(f"{path_prep}: legal-move counts don't match")
    return policy.Data(prep.to(device), torch.from_numpy(leg.astype(np.int16)).to(device),
                       (torch.cumsum(counts, 0) - counts).to(device), counts.to(device), [(path_prep, len(rec))])


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("--prep", required=True)
    b.add_argument("--out", required=True)
    b.add_argument("--chunk", type=int, default=10_000_000)
    b.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    info = build(CHESS_DATA / "human" / "prep" / a.prep, CHESS_DATA / "human" / "chunks" / a.out, a.chunk, a.seed)
    print(json.dumps({k: v for k, v in info.items() if k != "files"}, indent=1))


if __name__ == "__main__":
    main()
