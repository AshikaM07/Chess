"""Cross-band check on VALIDATION data (DESIGN.md, Phase 5; never the test
month): the model is told rating band X (both rating planes set to band X's
centre) and scored (top-1) on band Y's validation positions, for all 5 x 5
pairs. Also: the true ratings, the rating planes zeroed (which is rating
1500 in this encoding), and ratings shuffled across positions.

    python tools/human/crossband.py --run run1-pilot --data pilot-2026-10
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import policy  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
CHESS_DATA = Path(os.environ.get("PLY_DATA", ROOT.parent / "chess-data"))


def top1(model, data, idx, clock, rating=None, batch=4096, gen=None, pool=None):
    """rating: None (true), a number (both planes), 'zero', or 'shuffle'
    (each position gets the ratings of a random position from `pool`: all
    validation positions, every band)."""
    hits = 0
    perm = None
    if rating == "shuffle":
        perm = pool[torch.randint(len(pool), (len(idx),), generator=gen, device=idx.device)]
    with torch.no_grad():
        for i in range(0, len(idx), batch):
            j = idx[i:i + batch]
            x = policy.planes(data, j, clock)
            if rating == "zero":
                x[:, 19:21] = 0
            elif rating == "shuffle":
                x[:, 19:21] = policy.planes(data, perm[i:i + batch], clock)[:, 19:21]
            elif rating is not None:
                x[:, 19:21] = (rating - 1500) / 400
            with torch.autocast("cuda", dtype=torch.bfloat16, enabled=j.is_cuda):
                y = model(x)
            y = y.float() + policy.legal_mask(data, j)
            hits += int((y.argmax(1) == data.u16(68, j)).sum())
    return hits / len(idx)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--run", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("--checkpoint", default="best.pt")
    a = ap.parse_args()
    run = CHESS_DATA / "human" / "runs" / a.run
    s = json.loads((run / "settings.json").read_text())
    dev = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    data = policy.load(CHESS_DATA / "human" / "prep" / a.data, dev)
    val = policy.validation_mask(data)
    model = policy.Net(s["blocks"], s["filters"], head=s.get("head", "fc"), film=s.get("film", False)).to(dev)
    model.load_state_dict(torch.load(run / a.checkpoint, map_location=dev))
    model.eval()
    gen = torch.Generator(device=dev).manual_seed(1)
    band = data.prep[:, 67].long()
    pool = torch.nonzero(val).squeeze(1)
    out = {"run": a.run, "checkpoint": a.checkpoint, "told_x_scored_y": {}, "true": {}, "zero": {}, "shuffle": {}}
    for y, cy in enumerate(policy.BANDS):
        idx = torch.nonzero(val & (band == y)).squeeze(1)
        out["true"][cy] = top1(model, data, idx, s["clock"])
        out["zero"][cy] = top1(model, data, idx, s["clock"], "zero")
        out["shuffle"][cy] = top1(model, data, idx, s["clock"], "shuffle", gen=gen, pool=pool)
        for cx in policy.BANDS:
            out["told_x_scored_y"].setdefault(cx, {})[cy] = top1(model, data, idx, s["clock"], cx)
    (run / f"crossband_{a.checkpoint.replace('.pt', '')}.json").write_text(json.dumps(out, indent=1))
    print("top-1 (%), rows: rating given X; columns: scored on band Y")
    print("X \\ Y  " + "  ".join(f"{c:>6}" for c in policy.BANDS))
    for cx in policy.BANDS:
        row = out["told_x_scored_y"][cx]
        print(f"{cx:>6} " + "  ".join(f"{100 * row[cy]:6.2f}" for cy in policy.BANDS))
    for k in ("true", "zero", "shuffle"):
        print(f"{k:>6} " + "  ".join(f"{100 * out[k][cy]:6.2f}" for cy in policy.BANDS))
    diag = sum(out["told_x_scored_y"][c][c] >= max(out["told_x_scored_y"][x][c] for x in policy.BANDS) for c in
               policy.BANDS)
    print(f"columns peaking on the diagonal: {diag}/5")


if __name__ == "__main__":
    main()
