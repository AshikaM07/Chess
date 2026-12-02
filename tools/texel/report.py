"""Week 15: sanity table for a tuning run (old vs. tuned, both mean-centred).

    python tools/texel/report.py <run name> [<baseline run for 2b deltas>]
"""
import json, os, sys
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
S = json.load(open(os.path.join(ROOT, "tools", "texel", "dataset_settings.json")))
RUNS = os.path.join(S["data_dir"], S["name"], "runs")
PIECES = "PNBRQK"


def centre(w):
    w = np.array(w, float).copy()
    for ph in range(2):
        mu = w[ph, 5:53].mean(); w[ph, 5:53] -= mu; w[ph, 0] += mu
        for k in range(4):
            sl = slice(53 + 64 * k, 53 + 64 * (k + 1))
            mu = w[ph, sl].mean(); w[ph, sl] -= mu; w[ph, 1 + k] += mu
    return w


def sq(pesto):  # PeSTO index 0 = a8
    return "abcdefgh"[pesto % 8] + str(8 - pesto // 8)


r = json.load(open(os.path.join(RUNS, sys.argv[1] + ".json")))
old = np.rint(centre(r["start_int"]))
new = np.array(r["weights_int"], float)
print(f"run {r['name']}: lambda {r['lam']}, passes {r['passes']} (best {r['best_pass']}), K {r['K']:.4f}")
for k in ("before", "after", "rounded"):
    print(f"  {k:8s} train {r[k]['train_mse']:.6f}  val {r[k]['val_mse']:.6f}")

print("\nMaterial (table means folded in), mg / eg:")
for i, p in enumerate("PNBRQ"):
    print(f"  {p}: {old[0, i]:5.0f} / {old[1, i]:5.0f}  ->  {new[0, i]:5.0f} / {new[1, i]:5.0f}")
ok = all(new[ph, 0] < min(new[ph, 1], new[ph, 2]) and max(new[ph, 1], new[ph, 2]) < new[ph, 3] < new[ph, 4]
         for ph in range(2))
print(f"  order P < N,B < R < Q in both phases: {'yes' if ok else 'NO'}")

print("\nOther terms, mg / eg:")
rows = [("isolated pawn", 373)] + [(f"passed, rank {r_ + 2}", 374 + r_) for r_ in range(6)] + \
       [(f"mobility {p}", 380 + i) for i, p in enumerate("NBRQ")] + [("bishop pair", 384)] + \
       [(n, i) for n, i in (("doubled pawn", 385), ("rook open file", 386), ("rook half-open file", 387),
                            ("shield pushed", 388), ("shield missing", 389)) if i in r["active"]]
for name, i in rows:
    print(f"  {name:20s} {old[0, i]:5.0f} / {old[1, i]:5.0f}  ->  {new[0, i]:5.0f} / {new[1, i]:5.0f}")
flags = []
if not (new[0, 373] <= 0 and new[1, 373] <= 0): flags.append("isolated pawn not a penalty")
for ph in range(2):
    if any(np.diff(new[ph, 374:380]) < -5): flags.append(f"passed bonus not rising with rank ({'mg' if ph == 0 else 'eg'})")
if any(new[:, 380:384].ravel() < 0): flags.append("a negative mobility weight")
if not (new[0, 384] >= 0 and new[1, 384] >= 0): flags.append("bishop pair negative")

print("\nPiece-square tables (mean-centred), change per entry:")
for k, p in enumerate(PIECES):
    sl = range(5, 53) if p == "P" else range(53 + 64 * (k - 1), 53 + 64 * k)
    for ph, phn in ((0, "mg"), (1, "eg")):
        d = new[ph, list(sl)] - old[ph, list(sl)]
        j = int(np.argmax(np.abs(d)))
        pesto = (list(sl)[j] - 5 + 8) if p == "P" else (list(sl)[j] - 53) % 64
        print(f"  {p} {phn}: mean |change| {np.mean(np.abs(d)):5.1f}, max {d[j]:+5.0f} at {sq(pesto)} "
              f"(white's view), >50: {int(np.sum(np.abs(d) > 50))}, >100: {int(np.sum(np.abs(d) > 100))}")
        if np.sum(np.abs(d) > 100): flags.append(f"{p} {phn}: {int(np.sum(np.abs(d) > 100))} entries moved > 100")
print("\nFlags:", "; ".join(flags) if flags else "none")
