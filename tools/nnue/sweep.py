"""A lambda sweep: train one net per lambda with the same seed and split,
then export, compare and sanity-check each, and write a summary table.

    python tools/nnue/sweep.py --data main --prefix main --lams 0 0.1 0.25 0.5

Waits while the laptop is on battery and, between runs, until the GPU is
below COOL_C (at most 10 minutes). Nets: chess-data/nnue/nets/<prefix>-l<lam>/;
the table: chess-data/nnue/sweeps/<prefix>.md and .json.

The table's own-lambda validation losses aren't comparable across lambdas
(each is measured against a different target), so every net is also scored
on the same validation positions against the same targets: lambda = 0 (the
search score), 0.5, and 1 (the game result).
"""
import argparse
import json
import subprocess
import sys
import time
from pathlib import Path

import numpy as np
import psutil
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dataset  # noqa: E402
from train import CHESS_DATA, Net, target  # noqa: E402

HERE = Path(__file__).resolve().parent
COOL_C = 60
COMMON = (0.0, 0.5, 1.0)


def gpu_temp():
    try:
        out = subprocess.run(["nvidia-smi", "--query-gpu=temperature.gpu", "--format=csv,noheader,nounits"],
                             capture_output=True, text=True, timeout=20).stdout
        return float(out.split()[0])
    except Exception:
        return None


def wait_ready(log):
    while True:
        b = psutil.sensors_battery()
        if b is None or b.power_plugged:
            break
        log("on battery: waiting to be plugged in")
        time.sleep(60)
    t0 = time.time()
    while (t := gpu_temp()) is not None and t >= COOL_C and time.time() - t0 < 600:
        log(f"GPU {t:.0f} C: cooling before the next run")
        time.sleep(30)


def run(args, log):
    log("$ " + " ".join(args))
    p = subprocess.run([sys.executable, *args], capture_output=True, text=True)
    log(p.stdout[-3000:] + p.stderr[-3000:])
    if p.returncode:
        raise SystemExit(f"failed: {' '.join(args)}")
    return p.stdout


def choose(names, lams, errs, gids, resamples=2000, seed=1):
    """DESIGN.md's rule (fixed before the results): the lowest loss on the
    game-result target; if the top two are within noise (the 95% interval
    of a paired bootstrap over games of their difference contains 0), the
    one with lambda closer to 0.25 (equally close: the primary order).
    errs: per-position squared errors on the result target, one array per
    net, same positions; gids: each position's game."""
    g = int(gids.max()) + 1
    counts = np.bincount(gids, minlength=g).astype(np.float64)
    sums = [np.bincount(gids, weights=e, minlength=g) for e in errs]
    means = [s.sum() / counts.sum() for s in sums]
    order = sorted(range(len(names)), key=lambda i: means[i])
    first, second = order[0], order[1]
    w = np.random.default_rng(seed).multinomial(g, np.full(g, 1.0 / g), size=resamples).astype(np.float64)
    n = w @ counts
    diff = (w @ sums[second]) / n - (w @ sums[first]) / n
    lo, hi = np.percentile(diff, [2.5, 97.5])
    within = bool(lo <= 0.0 <= hi)
    pick = first
    if within:
        d1, d2 = abs(lams[first] - 0.25), abs(lams[second] - 0.25)
        if d2 < d1:
            pick = second
    return {
        "ranking_by_result_loss": [names[i] for i in order],
        "first": names[first], "second": names[second],
        "difference": float(means[second] - means[first]),
        "bootstrap_95": [float(lo), float(hi)], "resamples": resamples, "games": g,
        "within_noise": within, "chosen": names[pick],
        "why": ("top two within noise: the one with lambda closer to 0.25" if within and pick != first
                else "top two within noise, but the first is as close or closer to 0.25" if within
                else "lowest loss on the game-result target, outside the noise"),
    }


def common_losses(names, val, batch=65536):
    dev = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    stm, nstm = torch.from_numpy(val.stm).to(dev), torch.from_numpy(val.nstm).to(dev)
    score, result = torch.from_numpy(val.score).to(dev), torch.from_numpy(val.result).to(dev)
    out, errs = {}, []
    for name in names:
        m = Net().to(dev)
        m.load_state_dict(torch.load(CHESS_DATA / "nnue" / "nets" / name / "model.pt", map_location=dev))
        m.eval()
        sums = {lam: 0.0 for lam in COMMON}
        per_pos = []
        with torch.no_grad():
            for i in range(0, len(score), batch):
                p = torch.sigmoid(m(stm[i:i + batch].int(), nstm[i:i + batch].int()).float())
                for lam in COMMON:
                    e = (p - target(score[i:i + batch], result[i:i + batch], lam)) ** 2
                    sums[lam] += float(e.sum())
                    if lam == 1.0:
                        per_pos.append(e.double().cpu().numpy())
        out[name] = {f"vs_lam_{lam:g}": sums[lam] / len(score) for lam in COMMON}
        errs.append(np.concatenate(per_pos))
    return out, errs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    ap.add_argument("--prefix", required=True)
    ap.add_argument("--lams", type=float, nargs="+", default=[0, 0.1, 0.25, 0.5])
    ap.add_argument("--epochs", type=int, default=60)
    ap.add_argument("--patience", type=int, default=5)
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")  # the table has λ and °C
    sweeps = CHESS_DATA / "nnue" / "sweeps"
    sweeps.mkdir(parents=True, exist_ok=True)
    logf = open(sweeps / f"{a.prefix}.log", "a", buffering=1, encoding="utf-8")

    def log(msg):
        line = time.strftime("%Y-%m-%d %H:%M:%S ") + msg.rstrip()
        logf.write(line + "\n")
        print(line, flush=True)

    names = []
    for lam in a.lams:
        name = f"{a.prefix}-l{lam:g}"
        names.append(name)
        d = CHESS_DATA / "nnue" / "nets" / name
        if not (d / "settings.json").exists():
            wait_ready(log)
            run([str(HERE / "train.py"), "--data", a.data, "--name", name, "--lam", str(lam),
                 "--epochs", str(a.epochs), "--patience", str(a.patience), "--seed", str(a.seed)], log)
        if not (d / "compare.json").exists():
            run([str(HERE / "compare.py"), "--name", name], log)
        if not (d / "sanity.json").exists():
            run([str(HERE / "sanity.py"), "--name", name], log)

    _, val, info = dataset.load_run_cached(str(CHESS_DATA / "nnue" / "data" / a.data),
                                           str(CHESS_DATA / "nnue" / "cache"))
    common, errs = common_losses(names, val)
    decision = choose(names, a.lams, errs, dataset.game_ids(val.records))
    rows = []
    for name, lam in zip(names, a.lams):
        d = CHESS_DATA / "nnue" / "nets" / name
        st = json.loads((d / "settings.json").read_text())
        cmp_ = json.loads((d / "compare.json").read_text())
        san = json.loads((d / "sanity.json").read_text())
        rows.append({"name": name, "lam": lam, "net": st["net"], "best_epoch": st["best_epoch"],
                     "stopped": st.get("stopped_early"), "train_minutes": round(st["train_seconds"] / 60, 1),
                     "max_gpu_c": st["max_gpu_temp_c"], "own_val_loss": st["best_val_loss"], **common[name],
                     "cpp_vs_torch": cmp_, "margins": st["export_margins"], "sanity": san})
    (sweeps / f"{a.prefix}.json").write_text(json.dumps({"data": info, "rows": rows, "decision": decision},
                                                        indent=2) + "\n")

    def mat(r):
        m = r["sanity"]["material_cp"]
        return "/".join(str(m[k]["average"]) for k in ("pawn", "knight", "bishop", "rook", "queen"))

    lines = [f"Data: {info['train_kept']:,} training / {info['val_kept']:,} validation positions "
             f"({len(info['train_shards'])} / {len(info['val_shards'])} shards)", "",
             "| λ | net | best epoch | min | GPU max °C | own val loss | vs λ=0 | vs λ=0.5 | vs λ=1 | "
             "C++ vs PyTorch mean / p99 / max cp | exact, SIMD | P/N/B/R/Q cp | symmetry | corr | acc. headroom |",
             "|" + "---|" * 15]
    for r in rows:
        c = r["cpp_vs_torch"]
        lines.append(
            f"| {r['lam']:g} | {r['net']} | {r['best_epoch']} | {r['train_minutes']} | {r['max_gpu_c']} | "
            f"{r['own_val_loss']:.5f} | {r['vs_lam_0']:.5f} | {r['vs_lam_0.5']:.5f} | {r['vs_lam_1']:.5f} | "
            f"{c['mean_abs_diff_cp']} / {c['p99_abs_diff_cp']} / {c['max_abs_diff_cp']} | "
            f"{'yes' if c['cpp_equals_reference_exactly'] else 'NO'}, {c['cpp_path']} | {mat(r)} | "
            f"{r['sanity']['colour_symmetry']} | {r['sanity']['corr_with_search_score']} | "
            f"x{r['margins']['accumulator']['headroom']} |")
    lo, hi = decision["bootstrap_95"]
    lines += ["", f"Validation games: {info.get('val_games_detected')} found of "
                  f"{info.get('val_games_recorded')} recorded.",
              f"Ranking on the game-result target (λ = 1 scoring): {', '.join(decision['ranking_by_result_loss'])}.",
              f"Second − first: {decision['difference']:.6f}; 95% bootstrap over {decision['games']} games "
              f"({decision['resamples']} resamples): [{lo:.6f}, {hi:.6f}] → "
              f"{'within noise' if decision['within_noise'] else 'outside the noise'}.",
              f"**Chosen: {decision['chosen']}** ({decision['why']})."]
    (sweeps / f"{a.prefix}.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    log("summary:\n" + "\n".join(lines))


if __name__ == "__main__":
    main()
