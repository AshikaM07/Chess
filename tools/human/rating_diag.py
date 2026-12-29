"""How much the rating input changes the model's prediction (DESIGN.md,
Phase 5, pilot work; validation data only). For every validation position,
the model is run twice with both rating planes set to band A and to band B.
Reported overall and per band of the position:
  - top-move change: the share of positions whose most likely move differs;
  - KL(p_A || p_B) and KL(p_B || p_A), in nats, over legal moves;
  - total variation distance, 0.5 * sum |p_A - p_B|;
  - the probability given to the played move under A and under B.
Pairs: 1100 vs 1900 (the extremes) and 1500 vs 1700 (neighbours).

    python tools/human/rating_diag.py --run run1b-conv-pilot --data pilot-2026-10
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


def logp(model, data, j, clock, rating):
    x = policy.planes(data, j, clock)
    x[:, 19:21] = (rating - 1500) / 400
    with torch.autocast("cuda", dtype=torch.bfloat16, enabled=j.is_cuda):
        y = model(x)
    return torch.log_softmax(y.float() + policy.legal_mask(data, j), 1)


def compare(model, data, idx, clock, a, b, batch=4096):
    sums = {"n": 0, "top_change": 0.0, "kl_ab": 0.0, "kl_ba": 0.0, "tv": 0.0, "p_played_a": 0.0, "p_played_b": 0.0}
    with torch.no_grad():
        for i in range(0, len(idx), batch):
            j = idx[i:i + batch]
            la, lb = logp(model, data, j, clock, a), logp(model, data, j, clock, b)
            pa, pb = la.exp(), lb.exp()
            legal = torch.isfinite(la)
            za, zb = torch.where(legal, la, 0.0), torch.where(legal, lb, 0.0)
            t = data.u16(68, j)
            sums["n"] += len(j)
            sums["top_change"] += float((la.argmax(1) != lb.argmax(1)).sum())
            sums["kl_ab"] += float((pa * (za - zb)).sum())
            sums["kl_ba"] += float((pb * (zb - za)).sum())
            sums["tv"] += float(0.5 * (pa - pb).abs().sum())
            sums["p_played_a"] += float(pa.gather(1, t.unsqueeze(1)).sum())
            sums["p_played_b"] += float(pb.gather(1, t.unsqueeze(1)).sum())
    n = sums.pop("n")
    return {"n": n, **{k: v / n for k, v in sums.items()}}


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
    band = data.prep[:, 67].long()
    out = {}
    for pa, pb in ((1100, 1900), (1500, 1700)):
        key = f"{pa}_vs_{pb}"
        out[key] = {"all": compare(model, data, torch.nonzero(val).squeeze(1), s["clock"], pa, pb)}
        for y, cy in enumerate(policy.BANDS):
            out[key][str(cy)] = compare(model, data, torch.nonzero(val & (band == y)).squeeze(1), s["clock"], pa, pb)
    (run / f"rating_diag_{a.checkpoint.replace('.pt', '')}.json").write_text(json.dumps(out, indent=1))
    for key, rows in out.items():
        print(key)
        print(f"{'positions':>10} {'top change':>11} {'KL(A||B)':>9} {'KL(B||A)':>9} {'TV':>6} {'p(played|A)':>12} "
              f"{'p(played|B)':>12}")
        for name, r in rows.items():
            print(f"{name:>10} {100 * r['top_change']:10.2f}% {r['kl_ab']:9.4f} {r['kl_ba']:9.4f} {r['tv']:6.3f} "
                  f"{r['p_played_a']:12.4f} {r['p_played_b']:12.4f}")


if __name__ == "__main__":
    main()
