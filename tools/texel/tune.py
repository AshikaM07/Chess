"""Week 15 Texel tuning, step 2: fit K, then the weights (DESIGN.md).

Works only on the term counts step 1 saved; never calls the engine. Adam,
full batch, single-threaded, Idle priority, with an L2 penalty pulling each
weight toward its starting value. Early stop on validation error.
Checkpoints every 100 passes and resumes from one with the same run name.

    python tools/texel/tune.py fitk
    python tools/texel/tune.py tune --name base --lam 1e-7
    python tools/texel/tune.py tune --name doubled --lam 1e-7 --init base --extra 385
    python tools/texel/tune.py tune --name nopair --lam 1e-7 --init base --drop 384
"""
import os
os.environ.setdefault("OMP_NUM_THREADS", "1")
os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")
os.environ.setdefault("MKL_NUM_THREADS", "1")
import argparse, json, subprocess, sys, time

import numpy as np
import psutil
import scipy.sparse as sp

psutil.Process().nice(psutil.IDLE_PRIORITY_CLASS)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
S = json.load(open(os.path.join(ROOT, "tools", "texel", "dataset_settings.json")))
DATA = os.path.join(S["data_dir"], S["name"])
RUNS = os.path.join(DATA, "runs")
os.makedirs(RUNS, exist_ok=True)
NF = 390
BASE = list(range(385))
LN10 = np.log(10.0)


def load(name):
    cache = os.path.join(DATA, name + ".npz")
    if os.path.exists(cache):
        z = np.load(cache)
        X = sp.csr_matrix((z["data"], z["indices"], z["indptr"]), shape=(len(z["y"]), NF))
        return X, z["y"], z["phase"], z["white_static"]
    y, phase, ws, rows, cols, vals = [], [], [], [], [], []
    for i, line in enumerate(open(os.path.join(DATA, name + ".txt"))):
        head, fen, _ = line.split(" | ")
        parts = head.split()
        y.append(float(parts[0]))
        phase.append(int(parts[1]))
        stm_white = fen.split()[1] == "w"
        ws.append(int(parts[2]) if stm_white else -int(parts[2]))
        for t in parts[3:]:
            k, v = t.split(":")
            rows.append(i); cols.append(int(k)); vals.append(float(v))
    X = sp.csr_matrix((vals, (rows, cols)), shape=(len(y), NF))
    y, phase, ws = np.array(y), np.array(phase, float), np.array(ws, float)
    np.savez(cache, data=X.data, indices=X.indices, indptr=X.indptr, y=y, phase=phase, white_static=ws)
    return X, y, phase, ws


def start_weights():
    exe = os.path.join(ROOT, "build", "engine", "texel_extract.exe")
    out = subprocess.run([exe, "--weights"], capture_output=True, text=True, check=True).stdout
    w = np.zeros((2, NF))
    for line in out.splitlines():
        i, mg, eg = map(int, line.split())
        w[0, i], w[1, i] = mg, eg
    return w


def evals(X, phase, w):
    return ((X @ w[0]) * phase + (X @ w[1]) * (24 - phase)) / 24


def sigmoid(e, K):
    return 1.0 / (1.0 + np.power(10.0, -K * e / 400.0))


def mse(X, y, phase, w, K):
    return float(np.mean((y - sigmoid(evals(X, phase, w), K)) ** 2))


def fitk():
    X, y, phase, ws = load("train")
    w = start_weights()
    e = evals(X, phase, w)
    # The features must rebuild the engine's own static eval (to within the
    # engine's integer truncation).
    assert np.max(np.abs(e - ws)) < 1.0, np.max(np.abs(e - ws))
    lo, hi = 0.1, 5.0
    f = lambda K: float(np.mean((y - sigmoid(e, K)) ** 2))
    g = (np.sqrt(5) - 1) / 2
    a, b = hi - g * (hi - lo), lo + g * (hi - lo)
    for _ in range(80):
        if f(a) < f(b): hi, b = b, a; a = hi - g * (hi - lo)
        else: lo, a = a, b; b = lo + g * (hi - lo)
    K = (lo + hi) / 2
    Xv, yv, pv, wsv = load("val")
    res = {"K": K, "train_mse": f(K), "val_mse": mse(Xv, yv, pv, w, K), "train_positions": len(y),
           "val_positions": len(yv)}
    json.dump(res, open(os.path.join(DATA, "K.json"), "w"), indent=2)
    print(json.dumps(res, indent=2))


PASSED = slice(374, 380)  # passed bonus, relative ranks 2..7


def monotone(x):
    """Least-squares projection onto non-decreasing sequences (pool adjacent violators)."""
    blocks = []  # [mean, size]
    for v in x:
        blocks.append([v, 1])
        while len(blocks) > 1 and blocks[-2][0] > blocks[-1][0]:
            (m2, n2), (m1, n1) = blocks.pop(), blocks.pop()
            blocks.append([(m1 * n1 + m2 * n2) / (n1 + n2), n1 + n2])
    return np.concatenate([[m] * n for m, n in blocks])


def tune(a):
    K = json.load(open(os.path.join(DATA, "K.json")))["K"]
    X, y, phase, _ = load("train")
    Xv, yv, pv, _ = load("val")
    w0 = start_weights()
    if a.init:
        w0 = np.array(json.load(open(os.path.join(RUNS, a.init + ".json")))["weights_float"])
    active = set(BASE)
    if a.init:
        active |= set(json.load(open(os.path.join(RUNS, a.init + ".json")))["active"])
    active = (active | set(a.extra)) - set(a.drop)
    mask = np.zeros(NF, bool)
    mask[sorted(active)] = True
    w0 = w0.copy()
    w0[:, ~mask] = 0.0  # inactive terms contribute nothing
    w = w0.copy()
    m = np.zeros_like(w); v = np.zeros_like(w)
    b1, b2, eps = 0.9, 0.999, 1e-8
    XT = X.T.tocsr()
    pm, pe = phase / 24, (24 - phase) / 24
    best, best_w, best_ep, ep = float("inf"), w.copy(), 0, 0
    ck = os.path.join(RUNS, a.name + ".ckpt.npz")
    if os.path.exists(ck):
        z = np.load(ck)
        w, m, v, ep, best, best_w, best_ep = z["w"], z["m"], z["v"], int(z["ep"]), float(z["best"]), z["best_w"], int(z["best_ep"])
        print(f"resumed {a.name} at pass {ep}", flush=True)
    before = {"train_mse": mse(X, y, phase, w0, K), "val_mse": mse(Xv, yv, pv, w0, K)}
    t0 = time.time()
    while ep < a.max_epochs:
        e = evals(X, phase, w)
        s = sigmoid(e, K)
        r = (s - y) * s * (1 - s) * (LN10 * K / 400) * (2 / len(y))
        g = np.vstack([XT @ (r * pm), XT @ (r * pe)]) + 2 * a.lam * (w - w0)
        g[:, ~mask] = 0.0
        ep += 1
        m = b1 * m + (1 - b1) * g
        v = b2 * v + (1 - b2) * g * g
        w = w - a.lr * (m / (1 - b1 ** ep)) / (np.sqrt(v / (1 - b2 ** ep)) + eps)
        if a.monotone_passed:  # projected gradient: keep the passed bonus non-decreasing by rank
            for ph in range(2):
                w[ph, PASSED] = monotone(w[ph, PASSED])
        if ep % 10 == 0:
            ve = mse(Xv, yv, pv, w, K)
            if ve < best - 1e-9:
                best, best_w, best_ep = ve, w.copy(), ep
            if ep - best_ep >= a.patience:
                print(f"early stop at pass {ep}: validation best at pass {best_ep}", flush=True)
                break
        if ep % 100 == 0:
            np.savez(ck, w=w, m=m, v=v, ep=ep, best=best, best_w=best_w, best_ep=best_ep)
            print(f"pass {ep}: train {mse(X, y, phase, w, K):.7f} val {best:.7f} (best at {best_ep}) "
                  f"{time.time() - t0:.0f}s", flush=True)
    w = best_w
    after = {"train_mse": mse(X, y, phase, w, K), "val_mse": mse(Xv, yv, pv, w, K)}
    # Move each table's mean into material (eval unchanged: one table entry
    # per piece of that type), then round to integers.
    wr = w.copy()
    for ph in range(2):
        pawn = slice(5, 53)
        mu = wr[ph, pawn].mean(); wr[ph, pawn] -= mu; wr[ph, 0] += mu
        for k in range(4):  # N B R Q; the king's mean cancels (one king each)
            sl = slice(53 + 64 * k, 53 + 64 * (k + 1))
            mu = wr[ph, sl].mean(); wr[ph, sl] -= mu; wr[ph, 1 + k] += mu
    centred = {"train_mse": mse(X, y, phase, wr, K), "val_mse": mse(Xv, yv, pv, wr, K)}
    wi = np.rint(wr)
    rounded = {"train_mse": mse(X, y, phase, wi, K), "val_mse": mse(Xv, yv, pv, wi, K)}
    res = {"name": a.name, "lam": a.lam, "lr": a.lr, "K": K, "active": sorted(active), "init": a.init,
           "extra": a.extra, "drop": a.drop, "monotone_passed": a.monotone_passed, "passes": ep, "best_pass": best_ep,
           "before": before, "after": after, "centred": centred, "rounded": rounded,
           "weights_float": w.tolist(), "weights_int": wi.astype(int).tolist(),
           "start_int": np.rint(w0).astype(int).tolist(), "seconds": time.time() - t0}
    json.dump(res, open(os.path.join(RUNS, a.name + ".json"), "w"))
    if os.path.exists(ck):
        os.remove(ck)
    print(json.dumps({k: res[k] for k in ("name", "lam", "passes", "best_pass", "before", "after", "rounded")}),
          flush=True)


p = argparse.ArgumentParser()
p.add_argument("cmd", choices=["fitk", "tune"])
p.add_argument("--name")
p.add_argument("--lam", type=float, default=0.0)
p.add_argument("--lr", type=float, default=0.5)
p.add_argument("--init")
p.add_argument("--extra", type=int, nargs="*", default=[])
p.add_argument("--drop", type=int, nargs="*", default=[])
p.add_argument("--max-epochs", type=int, default=20000)
p.add_argument("--patience", type=int, default=500)
p.add_argument("--monotone-passed", action="store_true")
a = p.parse_args()
fitk() if a.cmd == "fitk" else tune(a)
