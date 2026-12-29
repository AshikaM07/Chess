"""Make a state.pt for a run that predates full checkpoints (full run 1),
from its epoch_NN.pt weights, so train_policy.py --resume can continue it.

    python tools/human/state_from_weights.py NAME EPOCH

What is rebuilt exactly:
- the best epoch, the stopping rule's counter and the learning rate (with
  its 0.3 cuts), replayed from epochs.jsonl up to EPOCH;
- the data-order generator, replayed: the same randperm calls the trainer
  made for epochs 1..EPOCH (one per chunk, of the chunk's filtered size, in
  each epoch's chunk order);
- the global RNG (seeded and used only by the model's initialisation).
What is not: Adam's moment estimates were never saved, so they start
fresh (a deviation: LOG.md and DESIGN.md say so for full run 1).
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import policy  # noqa: E402
from train_policy import CHESS_DATA  # noqa: E402


def filtered_size(path: Path, filter30: bool) -> int:
    rec = np.memmap(path, dtype=np.uint8, mode="r").reshape(-1, policy.PREP)
    if not filter30:
        return len(rec)
    t = rec[:, 74].astype(np.uint16) | (rec[:, 75].astype(np.uint16) << 8)
    return int((t >= 30).sum())


def build(name: str, epoch: int, device: str | None = None) -> dict:
    out = CHESS_DATA / "human" / "runs" / name
    a = json.loads((out / "settings.json").read_text())
    if (out / "state.pt").exists():
        sys.exit(f"{out}: already has a state.pt")
    if not a.get("chunks"):
        sys.exit("only chunked runs")
    dev = torch.device(device or ("cpu" if a["cpu"] else "cuda"))
    epochs = [json.loads(l) for l in (out / "epochs.jsonl").read_text().splitlines()]
    epochs = [e for e in epochs if e["epoch"] <= epoch]
    if [e["epoch"] for e in epochs] != list(range(1, epoch + 1)):
        sys.exit(f"epochs.jsonl doesn't hold epochs 1..{epoch}")
    best, bad, lr = None, 0, a["lr"]
    for e in epochs:
        if best is None or e["val"]["loss"] < best[1]:
            best, bad = (e["epoch"], e["val"]["loss"]), 0
        else:
            bad, lr = bad + 1, lr * 0.3
        if bad >= a["patience"]:
            sys.exit(f"the stopping rule ended this run at epoch {e['epoch']}")
    files = sorted((CHESS_DATA / "human" / "chunks" / a["chunks"]).glob("chunk_*.prep"))
    sizes = [filtered_size(f, a["filter30"]) for f in files]
    gen = torch.Generator(device=dev).manual_seed(a["seed"])
    for ep in range(1, epoch + 1):
        for c in torch.randperm(len(files), generator=torch.Generator().manual_seed(a["seed"] * 1000 + ep)).tolist():
            torch.randperm(sizes[c], generator=gen, device=dev)
    torch.manual_seed(a["seed"])
    model = policy.Net(a["blocks"], a["filters"], a["head"], a["film"])
    rng = torch.get_rng_state()
    model.load_state_dict(torch.load(out / f"epoch_{epoch:02d}.pt", map_location="cpu"))
    model.to(dev)
    opt = torch.optim.Adam(model.parameters(), lr=a["lr"])
    for g in opt.param_groups:
        g["lr"] = lr
    seconds = sum(e["seconds"] for e in epochs)
    state = {"epoch": epoch, "model": model.state_dict(), "opt": opt.state_dict(), "gen": gen.get_state(),
             "rng": rng, "best": best, "bad": bad, "seconds": seconds, "finished": None, "partial": None,
             "rebuilt": f"from epoch_{epoch:02d}.pt by state_from_weights.py: Adam's moments start fresh"}
    torch.save(state, out / "state.pt")
    return {"epoch": epoch, "best": best, "bad": bad, "lr": lr, "chunk_sizes": sizes, "seconds": seconds}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("name")
    ap.add_argument("epoch", type=int)
    a = ap.parse_args()
    print(json.dumps(build(a.name, a.epoch), indent=1))


if __name__ == "__main__":
    main()
