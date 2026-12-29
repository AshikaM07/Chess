"""Pause, stop, resume and check a human-model training run (train_policy.py).

    python tools/human/train_ctl.py status NAME   # state, epochs, best, stopping rule
    python tools/human/train_ctl.py pause NAME    # finish the current epoch, then stop
    python tools/human/train_ctl.py stop NAME     # stop within a few hundred steps; the epoch in progress is dropped
    python tools/human/train_ctl.py resume NAME   # continue from the last full checkpoint, at Idle, in the background

pause and stop only leave a file (PAUSE, STOP) in the run's folder: the
trainer checks for it, writes its checkpoint and exits by itself, so
nothing is killed. resume starts `train_policy.py --resume NAME` through
tools/run_idle.py, detached, its console in the run's console.log.
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path

import psutil

ROOT = Path(__file__).resolve().parents[2]
CHESS_DATA = Path(os.environ.get("PLY_DATA", ROOT.parent / "chess-data"))


def run_dir(name: str) -> Path:
    out = CHESS_DATA / "human" / "runs" / name
    if not (out / "settings.json").exists():
        sys.exit(f"{out}: no such run")
    return out


def trainer(name: str) -> psutil.Process | None:
    """The live train_policy.py process for this run, if any (by its command line)."""
    for p in psutil.process_iter(["cmdline"]):
        cmd = p.info["cmdline"] or []
        if any(c.endswith("train_policy.py") for c in cmd) and (name in cmd) and "run_idle.py" not in " ".join(cmd):
            return p
    return None


def status(name: str) -> dict:
    out = run_dir(name)
    st = json.loads((out / "status.json").read_text()) if (out / "status.json").exists() else {}
    epochs = [json.loads(l) for l in (out / "epochs.jsonl").read_text().splitlines()] \
        if (out / "epochs.jsonl").exists() else []
    p = trainer(name)
    state = st.get("state") or ("running" if p else "not running")
    if state == "running" and p is None:
        state = "not running (ended without a final status: crashed or killed)"
    rep = {"run": name, "state": state, "process": p.pid if p else None, "epochs_done": len(epochs),
           "full_checkpoint": (out / "state.pt").exists(),
           "pause_requested": (out / "PAUSE").exists(), "stop_requested": (out / "STOP").exists()}
    if epochs:
        best = min(epochs, key=lambda e: e["val"]["loss"])
        last = epochs[-1]
        rep.update(best_epoch=best["epoch"], best_val_loss=round(best["val"]["loss"], 4),
                   last_epoch=last["epoch"], last_val_loss=round(last["val"]["loss"], 4),
                   last_top1=round(last["val"]["top1"], 4), last_seconds=last["seconds"])
    for k in ("epochs_without_new_best", "patience", "lr", "epoch_cap", "updated"):
        if k in st:
            rep[k] = st[k]
    if (out / "result.json").exists():
        rep["result"] = json.loads((out / "result.json").read_text())
    return rep


def request(name: str, what: str) -> str:
    out = run_dir(name)
    if trainer(name) is None:
        return f"{name}: no trainer running"
    if not (out / "status.json").exists():
        return (f"{name}: this trainer predates pause/stop (no status.json), so it won't see the request; "
                "wait for its run to end")
    (out / what).write_text("")
    return f"{name}: {what} requested ({'after the current epoch' if what == 'PAUSE' else 'within a few hundred steps'})"


def resume(name: str) -> str:
    out = run_dir(name)
    if trainer(name):
        return f"{name}: already running"
    if not (out / "state.pt").exists() and (out / "epochs.jsonl").exists():
        return f"{name}: no state.pt (a run from before full checkpoints): it can't be resumed exactly"
    for f in ("PAUSE", "STOP"):  # old requests: the resumed trainer would act on them at once
        (out / f).unlink(missing_ok=True)
    log = open(out / "console.log", "a")
    flags = (subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP) if os.name == "nt" else 0
    p = subprocess.Popen([sys.executable, str(ROOT / "tools" / "run_idle.py"), sys.executable,
                          str(ROOT / "tools" / "human" / "train_policy.py"), "--resume", name],
                         stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                         creationflags=flags, start_new_session=os.name != "nt", env=os.environ)
    return f"{name}: resuming (pid {p.pid}); console in {out / 'console.log'}"


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("status", "pause", "stop", "resume"):
        sys.exit(__doc__)
    cmd, name = sys.argv[1:]
    if cmd == "status":
        print(json.dumps(status(name), indent=1))
    elif cmd == "pause":
        print(request(name, "PAUSE"))
    elif cmd == "stop":
        print(request(name, "STOP"))
    else:
        print(resume(name))


if __name__ == "__main__":
    main()
