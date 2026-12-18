"""Calibrate a trained net's output scale (DESIGN.md, "Calibrating the
output scale"): ONE multiplier k so that k x the net's eval matches the
search scores 1:1 on the validation set, baked into the export.

    python tools/nnue/calibrate.py --name main-l0.5 --data main

k minimises the squared error between sigmoid(k * eval / 400) and
sigmoid(search score / 400), over every validation position: the scale the
net was trained on, where a large score's error counts no more than its
win probability does. The least-squares slope through the origin in
centipawns (positions with |score| <= 1,000) is reported beside it as a
check, not used.

Writes nets/<name>-cal: model.pt with the output layer (w2, b2) times k,
the net exported from it, val.bin, and settings.json with the fit. Then
run compare.py and sanity.py on it as on any net. No training.
"""
import argparse
import json
import shutil
import sys
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dataset  # noqa: E402
import export  # noqa: E402
from train import CHESS_DATA, Net  # noqa: E402

CP_CHECK_LIMIT = 1000


def sigmoid(x):
    return 1.0 / (1.0 + np.exp(-x))


def wdl_loss(k: float, ev: np.ndarray, score: np.ndarray) -> float:
    return float(np.mean((sigmoid(k * ev / export.SCALE) - sigmoid(score / export.SCALE)) ** 2))


def fit_scale(ev: np.ndarray, score: np.ndarray, lo=0.05, hi=5.0, tol=1e-6) -> float:
    """The k in [lo, hi] minimising wdl_loss (golden-section search; the
    loss is unimodal in k for any eval that correlates with the score)."""
    g = (np.sqrt(5) - 1) / 2
    a, b = lo, hi
    c, d = b - g * (b - a), a + g * (b - a)
    fc, fd = wdl_loss(c, ev, score), wdl_loss(d, ev, score)
    while b - a > tol:
        if fc < fd:
            b, d, fd = d, c, fc
            c = b - g * (b - a)
            fc = wdl_loss(c, ev, score)
        else:
            a, c, fc = c, d, fd
            d = a + g * (b - a)
            fd = wdl_loss(d, ev, score)
    return (a + b) / 2


def cp_slope(ev: np.ndarray, score: np.ndarray, limit=CP_CHECK_LIMIT) -> float:
    """Least-squares k for score ~ k * eval through the origin, |score| <= limit."""
    m = np.abs(score) <= limit
    return float(np.dot(ev[m], score[m]) / np.dot(ev[m], ev[m]))


def scale_output(model: Net, k: float) -> None:
    with torch.no_grad():
        model.out.weight.mul_(k)
        model.out.bias.mul_(k)


def float_eval_cp(model: Net, stm: np.ndarray, nstm: np.ndarray, batch=65536) -> np.ndarray:
    out = []
    with torch.no_grad():
        for i in range(0, len(stm), batch):
            y = model(torch.from_numpy(stm[i:i + batch]).int(), torch.from_numpy(nstm[i:i + batch]).int())
            out.append(y.double().numpy())
    return np.concatenate(out) * export.SCALE


def validation(data: str, val_every: int):
    """The validation split only, from the sweep's cache (built by train.py)."""
    run_dir = CHESS_DATA / "nnue" / "data" / data
    files = dataset.shard_files(str(run_dir))
    path = CHESS_DATA / "nnue" / "cache" / f"{data}-{len(files)}shards-val{val_every}.npz"
    if not path.exists():
        sys.exit(f"no cache {path}: train a net on this data first")
    z = np.load(path, allow_pickle=False)
    return z["val_stm"], z["val_nstm"], z["val_score"].astype(np.float64)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("--val-every", type=int, default=20)
    a = ap.parse_args()
    src = CHESS_DATA / "nnue" / "nets" / a.name
    dst = CHESS_DATA / "nnue" / "nets" / f"{a.name}-cal"
    settings = json.loads((src / "settings.json").read_text())

    model = Net()
    model.load_state_dict(torch.load(src / "model.pt", map_location="cpu"))
    model.eval()
    torch.set_num_threads(1)
    stm, nstm, score = validation(a.data, a.val_every)
    ev = float_eval_cp(model, stm, nstm)

    k = fit_scale(ev, score)
    fit = {
        "factor": round(k, 6),
        "method": "argmin_k mean (sigmoid(k*eval/400) - sigmoid(score/400))^2, all validation positions",
        "positions": len(score),
        "wdl_loss_before": wdl_loss(1.0, ev, score),
        "wdl_loss_after": wdl_loss(k, ev, score),
        "cp_slope_check": round(cp_slope(ev, score), 4),
        "cp_slope_check_positions": int((np.abs(score) <= CP_CHECK_LIMIT).sum()),
        "mean_abs_eval_cp_before": round(float(np.abs(ev).mean()), 1),
        "mean_abs_eval_cp_after": round(float(np.abs(k * ev).mean()), 1),
        "mean_abs_search_score_cp": round(float(np.abs(score).mean()), 1),
    }

    scale_output(model, k)
    q = export.quantize(*model.float_weights())  # raises if anything could overflow
    data = export.to_bytes(q)
    net = f"ply-{export.sha8(data)}.nnue"
    dst.mkdir(parents=True, exist_ok=True)
    torch.save(model.state_dict(), dst / "model.pt")
    (dst / net).write_bytes(data)
    shutil.copy2(src / "val.bin", dst / "val.bin")
    out = dict(settings, name=dst.name, net=net, export_margins=q.margins,
               calibrated_from={"name": a.name, "net": settings["net"]}, calibration=fit)
    (dst / "settings.json").write_text(json.dumps(out, indent=2) + "\n")
    print(json.dumps(fit, indent=2))
    print(f"exported {dst / net}")
    print("export margins:\n" + export.format_margins(q.margins))


if __name__ == "__main__":
    main()
