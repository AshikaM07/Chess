"""Train a net on a datagen run, then export it (DESIGN.md, Phase 4,
"Training"). Only when the owner says so, laptop plugged in.

    python tools/nnue/train.py --data pilot --name pilot-tiny --epochs 20
    python tools/nnue/train.py --data main --name main-l0.1 --lam 0.1 --epochs 60 --patience 5
    python tools/nnue/train.py --data main+nnue1 --name both-l0.5 --lam 0.5 --epochs 60 --patience 5

--data a+b: the runs are pooled, each split into training and validation on
its own (dataset.load_run), duplicates removed across all of them.

--patience N: early stopping, after N epochs without a better validation
loss; the best epoch's weights are the ones saved and exported.

Writes chess-data/nnue/nets/<name>/ (refuses an existing name):
  model.pt          float weights
  ply-<sha8>.nnue   the quantized net (export.py)
  settings.json     arguments, data shards and counts, seeds, git commit,
                    torch and GPU, timings, the final losses
  loss.csv          per epoch: train and validation loss, learning rate
  gpu.csv           every 30 s: GPU temperature, power, load
  val.bin           up to 10,000 validation records, for compare.py

Target: lam * result + (1 - lam) * sigmoid(score / 400), side to move's
view; loss: MSE between sigmoid(output) and it. Adam with cosine decay,
bf16 autocast. After each step the weights are clamped so each one fits
its int16 once scaled: W1 and b1 to +-32767/QA (about 128.50), w2 to
+-32767/QB (about 127.996). The sums aren't bounded by that: the export's
accumulator and output checks refuse a net that could overflow, with its
margins in settings.json. Stops if the GPU reaches GPU_LIMIT_C.
"""
from __future__ import annotations

import argparse
import csv
import json
import os
import subprocess
import sys
import threading
import time
from pathlib import Path

import numpy as np
import psutil
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dataset  # noqa: E402
import export  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
CHESS_DATA = Path(os.environ.get("PLY_DATA", ROOT.parent / "chess-data"))
W1_LIMIT = 32767 / export.QA  # W1 and b1: fits int16 at QA
W2_LIMIT = 32767 / export.QB  # w2: fits int16 at QB
GPU_LIMIT_C = 87


class Net(nn.Module):
    def __init__(self):
        super().__init__()
        # Row INPUTS is the padding (zero, never trained); with 1 bucket it is
        # row 768 = dataset.PAD, as before.
        self.ft = nn.EmbeddingBag(export.INPUTS + 1, export.HIDDEN, mode="sum", padding_idx=export.INPUTS)
        self.ft_bias = nn.Parameter(torch.zeros(export.HIDDEN))
        self.out = nn.Linear(2 * export.HIDDEN, 1)
        with torch.no_grad():
            self.ft.weight.normal_(0.0, 0.05)
            self.ft.weight[export.INPUTS].zero_()
            self.ft_bias.fill_(0.1)

    def forward(self, stm, nstm):
        if export.BUCKETS > 1:  # the cached 768-space indices -> bucketed inputs
            stm, nstm = bucketize(stm), bucketize(nstm)
        us = self.ft(stm) + self.ft_bias
        them = self.ft(nstm) + self.ft_bias
        return self.out(torch.clamp(torch.cat([us, them], dim=1), 0.0, 1.0)).squeeze(1)

    def clamp_weights(self):
        with torch.no_grad():
            self.ft.weight.clamp_(-W1_LIMIT, W1_LIMIT)
            self.ft_bias.clamp_(-W1_LIMIT, W1_LIMIT)
            self.out.weight.clamp_(-W2_LIMIT, W2_LIMIT)

    def float_weights(self):
        """(W1 (INPUTS, HIDDEN), b1, w2 (2 * HIDDEN,), b2) as numpy, for export.quantize."""
        return (self.ft.weight[:export.INPUTS].detach().cpu().double().numpy(),
                self.ft_bias.detach().cpu().double().numpy(),
                self.out.weight[0].detach().cpu().double().numpy(),
                float(self.out.bias.detach()[0]))


_BUCKET_OF = {}


def bucketize(feat):
    """export.bucketize on the GPU: (N, 32) cached indices -> bucketed ones."""
    f = feat.long()
    if export.BUCKETS == 1:
        return torch.where(f == export.PAD, torch.full_like(f, export.INPUTS), f)
    table = _BUCKET_OF.setdefault(f.device, torch.from_numpy(export.BUCKET_OF).to(f.device))
    king = (f >= export.OWN_KING) & (f < export.OWN_KING + 64)
    ksq = torch.where(king, f - export.OWN_KING, torch.zeros_like(f)).amax(dim=1)
    return torch.where(f == export.PAD, torch.full_like(f, export.INPUTS),
                       f + table[ksq].unsqueeze(1) * export.FEATURES)


def target(score, result, lam):
    return lam * result + (1.0 - lam) * torch.sigmoid(score / export.SCALE)


class GpuLog(threading.Thread):
    def __init__(self, path: Path):
        super().__init__(daemon=True)
        self.path, self.stop, self.too_hot, self.max_temp = path, threading.Event(), False, None

    def run(self):
        with open(self.path, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["time", "temp_c", "power_w", "load_pct"])
            while not self.stop.is_set():
                try:
                    out = subprocess.run(
                        ["nvidia-smi", "--query-gpu=temperature.gpu,power.draw,utilization.gpu",
                         "--format=csv,noheader,nounits"], capture_output=True, text=True, timeout=20).stdout
                    t, p, u = [x.strip() for x in out.splitlines()[0].split(",")]
                    w.writerow([time.strftime("%H:%M:%S"), t, p, u])
                    f.flush()
                    temp = float(t)
                    self.max_temp = max(self.max_temp or temp, temp)
                    if temp >= GPU_LIMIT_C:
                        self.too_hot = True
                except Exception:
                    pass
                self.stop.wait(30)


def to_gpu(split: dataset.Split, dev):
    return (torch.from_numpy(split.stm).to(dev), torch.from_numpy(split.nstm).to(dev),
            torch.from_numpy(split.score).to(dev), torch.from_numpy(split.result).to(dev))


def evaluate_loss(model, data, lam, batch):
    stm, nstm, score, result = data
    total, n = 0.0, len(score)
    with torch.no_grad(), torch.autocast("cuda", dtype=torch.bfloat16, enabled=stm.is_cuda):
        for i in range(0, n, batch):
            y = model(stm[i:i + batch].int(), nstm[i:i + batch].int()).float()
            t = target(score[i:i + batch], result[i:i + batch], lam)
            total += float(((torch.sigmoid(y) - t) ** 2).sum())
    return total / max(n, 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True,
                    help='run name in chess-data/nnue/data; "a+b" pools runs (each split on its own)')
    ap.add_argument("--name", required=True)
    ap.add_argument("--epochs", type=int, default=20)
    ap.add_argument("--lam", type=float, default=0.1)
    ap.add_argument("--batch", type=int, default=16384)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--val-every", type=int, default=20)
    ap.add_argument("--patience", type=int, default=0, help="early stopping; 0 = off")
    a = ap.parse_args()

    b = psutil.sensors_battery()
    if b is not None and not b.power_plugged:
        sys.exit("on battery: training runs only plugged in")
    if not torch.cuda.is_available():
        sys.exit("no CUDA GPU")
    out = CHESS_DATA / "nnue" / "nets" / a.name
    if out.exists():
        sys.exit(f"{out} exists: choose another --name")
    out.mkdir(parents=True)
    psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS if os.name == "nt" else 10)
    torch.set_num_threads(1)
    torch.manual_seed(a.seed)
    dev = torch.device("cuda")

    t0 = time.time()
    tr, va, info = dataset.load_run_cached(dataset.run_dirs(str(CHESS_DATA / "nnue" / "data"), a.data),
                                           str(CHESS_DATA / "nnue" / "cache"), a.val_every)
    print(f"data: {info['train_kept']:,} train / {info['val_kept']:,} validation positions "
          f"({info['train_records']:,} / {info['val_records']:,} before duplicates), {time.time() - t0:.1f} s")
    np.asarray(va.records[:10000]).tofile(out / "val.bin")
    train_t, val_t = to_gpu(tr, dev), to_gpu(va, dev)

    model = Net().to(dev)
    opt = torch.optim.Adam(model.parameters(), lr=a.lr)
    steps_per_epoch = (len(tr.score) + a.batch - 1) // a.batch
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=a.epochs * steps_per_epoch, eta_min=a.lr * 0.05)
    gen = torch.Generator(device=dev).manual_seed(a.seed)

    gpu = GpuLog(out / "gpu.csv")
    gpu.start()
    stopped = None
    best_loss, best_epoch, best_state, since_best = float("inf"), 0, None, 0
    with open(out / "loss.csv", "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["epoch", "train_loss", "val_loss", "lr", "seconds"])
        t_train = time.time()
        for epoch in range(1, a.epochs + 1):
            if gpu.too_hot:
                stopped = f"GPU reached {GPU_LIMIT_C} C"
                break
            perm = torch.randperm(len(tr.score), device=dev, generator=gen)
            stm, nstm, score, result = train_t
            total = 0.0
            model.train()
            for i in range(0, len(perm), a.batch):
                idx = perm[i:i + a.batch]
                with torch.autocast("cuda", dtype=torch.bfloat16):
                    y = model(stm[idx].int(), nstm[idx].int()).float()
                loss = ((torch.sigmoid(y) - target(score[idx], result[idx], a.lam)) ** 2).mean()
                opt.zero_grad(set_to_none=True)
                loss.backward()
                opt.step()
                sched.step()
                model.clamp_weights()
                total += loss.item() * len(idx)
            model.eval()
            tl, vl = total / len(perm), evaluate_loss(model, val_t, a.lam, a.batch)
            w.writerow([epoch, f"{tl:.6f}", f"{vl:.6f}", f"{sched.get_last_lr()[0]:.3g}", f"{time.time() - t_train:.1f}"])
            f.flush()
            print(f"epoch {epoch:3d}  train {tl:.6f}  val {vl:.6f}  {time.time() - t_train:.0f} s", flush=True)
            if vl < best_loss:
                best_loss, best_epoch, since_best = vl, epoch, 0
                best_state = {k: v.detach().clone() for k, v in model.state_dict().items()}
            else:
                since_best += 1
                if a.patience and since_best >= a.patience:
                    stopped = f"early stop: no better validation loss for {a.patience} epochs"
                    break
    gpu.stop.set()
    gpu.join(5)

    if best_state is not None:
        model.load_state_dict(best_state)  # the best epoch, not the last
    torch.save(model.state_dict(), out / "model.pt")
    q = export.quantize(*model.float_weights())  # raises if anything could overflow
    print("export margins:\n" + export.format_margins(q.margins))
    data = export.to_bytes(q)
    net_name = f"ply-{export.sha8(data)}.nnue"
    (out / net_name).write_bytes(data)
    commit = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    settings = {**vars(a), "net": net_name, "hidden": export.HIDDEN, "buckets": export.BUCKETS, "qa": export.QA, "qb": export.QB,
                "export_margins": q.margins, "git_commit": commit, "data": info,
                "torch": torch.__version__, "gpu": torch.cuda.get_device_name(0),
                "train_seconds": round(time.time() - t0, 1), "max_gpu_temp_c": gpu.max_temp,
                "best_epoch": best_epoch, "best_val_loss": best_loss,
                "stopped_early": stopped, "finished": time.strftime("%Y-%m-%d %H:%M:%S")}
    (out / "settings.json").write_text(json.dumps(settings, indent=2) + "\n")
    print(f"saved {out / net_name}" + (f" (stopped early: {stopped})" if stopped else ""))


if __name__ == "__main__":
    main()
