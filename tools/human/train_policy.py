"""Train the human-move model (DESIGN.md, Phase 5, "Weeks 5-9").

    python tools/human/train_policy.py --data pilot-2026-10 --name run1-pilot --filter30

--data: a human_prep output in chess-data/human/prep/. Validation is 5% of
its GAMES (policy.validation_mask); the test month is never read here.
Run 1 is --filter30 (training positions with under 30 s left before the
move dropped) and no --clock. Every epoch: train loss, and on ALL
validation positions (the same for every run) the loss and top-1/3/5
overall and per band, plus top-1 on the >= 30 s subset; the GPU's highest
temperature; the time. The epoch with the lowest validation loss is kept
(best.pt); training stops after --patience epochs without a new best (the
learning rate is cut by 0.3 at each). Stops at once if the GPU reaches 87 C
(train.py's guard), pauses on battery, and stops with exit 2 if any
validation top-1 passes 65% (the owner's leakage alarm). --min-delta adds
the owner's minimum-improvement rule (min_delta_stop below); whichever
rule or the epoch cap comes first ends the run.

Pause and resume (tools/human/train_ctl.py: pause, stop, resume, status):
after every training chunk (about 5 min of a full run) and every epoch, a
full checkpoint, state.pt, is written atomically: the weights, Adam's
state, the learning rate, the epoch, how far into the epoch (chunks done
and their running loss), the best so far, the stopping rule's counter,
the data-order generator and the global RNG. A file PAUSE in the run's
folder stops the run after the current epoch (exit 4); STOP stops it at
the next chunk's end, or within 200 steps, dropping only the chunk in
progress (exit 5). `--resume NAME` continues from state.pt with the run's
own settings: the same chunk order, the next chunk, the same shuffles and
stopping-rule state, as if never stopped. A GPU stop (87 C, exit 3)
resumes the same way.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
import time
from pathlib import Path

import psutil
import torch
import torch.nn.functional as F

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "nnue"))
import policy  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
CHESS_DATA = Path(os.environ.get("PLY_DATA", ROOT.parent / "chess-data"))
ALARM_TOP1 = 0.65


def min_delta_stop(recs, delta, after_cuts, n=2):
    """The owner's minimum-improvement rule (DESIGN.md, "The minimum-
    improvement rule"): True once n epochs in a row each improve the
    validation loss by less than delta (improvement = the previous epoch's
    val loss minus this epoch's), counting only epochs trained after the
    learning rate was cut after_cuts times. recs: epochs.jsonl's records in
    order (each "lr" is the rate the epoch trained at). delta <= 0: off.
    Works on a logged history too, so a resume checks the epochs before it."""
    if delta <= 0:
        return False
    cuts = run = 0
    for i in range(1, len(recs)):
        if recs[i]["lr"] < recs[i - 1]["lr"]:
            cuts += 1
        if cuts < after_cuts:
            run = 0
            continue
        run = run + 1 if recs[i - 1]["val"]["loss"] - recs[i]["val"]["loss"] < delta else 0
        if run >= n:
            return True
    return False


def keep_awake(on: bool) -> bool:
    """Asks Windows not to sleep while this process runs (SetThreadExecutionState
    with ES_CONTINUOUS | ES_SYSTEM_REQUIRED); on=False clears the request.
    No system setting changes, and the request ends with the process anyway.
    Run 1 lost 24 min to Modern Standby without it (LOG.md). A lid close or
    the power button still puts the laptop to sleep. Not Windows: no-op."""
    if os.name != "nt":
        return False
    import ctypes
    ES_CONTINUOUS, ES_SYSTEM_REQUIRED = 0x80000000, 0x00000001
    flags = ES_CONTINUOUS | (ES_SYSTEM_REQUIRED if on else 0)
    return ctypes.windll.kernel32.SetThreadExecutionState(flags) != 0


def wait_for_power(say=print):
    paused = False
    while True:
        b = psutil.sensors_battery()
        if b is None or b.power_plugged:
            break
        if not paused:
            say("on battery: training paused (checking every minute)")
            paused = True
        time.sleep(60)
    if paused:
        say("on mains power: resuming")


def evaluate(model, data, idx, clock, batch=4096):
    """Loss and top-1/3/5 on idx, overall and per band; top-1 with >= 30 s."""
    model.eval()
    n = len(idx)
    band = data.prep[idx, 67].long()
    tm = data.u16(74, idx)
    hits = torch.zeros(3, n, device=idx.device)
    loss = torch.zeros(n, device=idx.device)
    with torch.no_grad():
        for i in range(0, n, batch):
            j = idx[i:i + batch]
            with torch.autocast("cuda", dtype=torch.bfloat16, enabled=j.is_cuda):
                y = model(policy.planes(data, j, clock))
            y = y.float() + policy.legal_mask(data, j)
            t = data.u16(68, j)
            loss[i:i + batch] = F.cross_entropy(y, t, reduction="none")
            top = y.topk(5, dim=1).indices
            hit = top == t.unsqueeze(1)
            for k, kk in enumerate((1, 3, 5)):
                hits[k, i:i + batch] = hit[:, :kk].any(1).float()
    model.train()
    out = {"loss": float(loss.mean()), "n": n}
    for k, kk in enumerate((1, 3, 5)):
        out[f"top{kk}"] = float(hits[k].mean())
    out["bands"] = {}
    for b, centre in enumerate(policy.BANDS):
        m = band == b
        if m.any():
            out["bands"][str(centre)] = {"n": int(m.sum()), "loss": float(loss[m].mean()),
                                         **{f"top{kk}": float(hits[k][m].mean()) for k, kk in enumerate((1, 3, 5))}}
    m30 = tm >= 30
    out["top1_30s_plus"] = float(hits[0][m30].mean()) if m30.any() else None
    out["n_30s_plus"] = int(m30.sum())
    return out


def main():
    ap = argparse.ArgumentParser()
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--data", help="a human_prep output, held on the GPU whole (pilots)")
    src.add_argument("--chunks", help="a chunks.py output: one chunk on the GPU at a time (full runs)")
    src.add_argument("--resume", metavar="NAME", help="continue run NAME from its state.pt, with its own settings")
    ap.add_argument("--name")
    ap.add_argument("--filter30", action="store_true", help="drop training positions with under 30 s left")
    ap.add_argument("--clock", action="store_true", help="feed the four clock inputs")
    ap.add_argument("--blocks", type=int, default=6)
    ap.add_argument("--filters", type=int, default=64)
    ap.add_argument("--head", choices=("fc", "conv"), default="fc")
    ap.add_argument("--film", action="store_true", help="the ratings also scale and shift every block")
    ap.add_argument("--epochs", type=int, default=40,
                    help="a cap only: the stopping rule (--patience) is meant to end the run (pilots used 12)")
    ap.add_argument("--patience", type=int, default=2)
    ap.add_argument("--min-delta", type=float, default=0.0,
                    help="the minimum-improvement rule: stop after 2 epochs in a row improving val loss by less "
                         "than this (0: off; full runs 1-3: 0.002). With --resume: adds the rule to a run "
                         "started without it")
    ap.add_argument("--min-delta-after-cuts", type=int, default=2,
                    help="the rule counts only epochs trained after this many learning-rate cuts")
    ap.add_argument("--batch", type=int, default=1024)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--max-train", type=int, default=0, help="for tests: use only the first N training positions")
    ap.add_argument("--cpu", action="store_true", help="for tests")
    ap.add_argument("--alarm-top1", type=float, default=ALARM_TOP1, help="for tests only: the leakage alarm's level")
    a = ap.parse_args()
    resume, added = a.resume, {}
    if resume:
        out = CHESS_DATA / "human" / "runs" / resume
        if not (out / "settings.json").exists():
            sys.exit(f"{out}: no such run")
        if (out / "ALARM.txt").exists():
            sys.exit(f"{out}: stopped by the leakage alarm: check before resuming")
        saved = json.loads((out / "settings.json").read_text())
        cli = vars(a)
        # The rule's settings may be added to a run started without them (full
        # run 1, the owner's decision); a run that has them keeps its own.
        added = {k: cli[k] for k in ("min_delta", "min_delta_after_cuts")
                 if k not in saved and cli[k] != ap.get_default(k)}
        if added:
            saved.update(added)
            saved.setdefault("added_on_resume", {}).update({k: time.strftime("%Y-%m-%d %H:%M") for k in added})
            (out / "settings.json").write_text(json.dumps(saved, indent=1))
        a = argparse.Namespace(**{**cli, **{k: saved[k] for k in cli if k in saved}})
        a.resume, a.alarm_top1 = resume, saved.get("alarm_top1", ALARM_TOP1)
    elif not a.name:
        ap.error("--name is required with --data or --chunks")

    if not a.cpu:
        b = psutil.sensors_battery()
        if b is not None and not b.power_plugged:
            sys.exit("on battery: training runs only plugged in")
        if not torch.cuda.is_available():
            sys.exit("no CUDA GPU")
    out = CHESS_DATA / "human" / "runs" / a.name
    if not resume:
        if out.exists():
            sys.exit(f"{out} exists: choose another --name")
        out.mkdir(parents=True)
    state = torch.load(out / "state.pt", weights_only=False) if resume and (out / "state.pt").exists() else None
    if resume and not state and (out / "epochs.jsonl").exists() and (out / "epochs.jsonl").read_text().strip():
        sys.exit(f"{out}: epochs done but no state.pt (a run from before full checkpoints): it can't be resumed exactly")
    if state and state["finished"]:
        sys.exit(f"{out}: already finished ({state['finished']})")
    psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS if os.name == "nt" else 10)
    torch.set_num_threads(1)
    torch.manual_seed(a.seed)
    dev = torch.device("cpu" if a.cpu else "cuda")
    log = open(out / "train.log", "a")

    def say(msg):
        line = f"{time.strftime('%H:%M:%S')} {msg}"
        print(line, flush=True)
        log.write(line + "\n")
        log.flush()

    t0 = time.time()
    if a.data:
        data = policy.load(CHESS_DATA / "human" / "prep" / a.data, dev)
        val = policy.validation_mask(data)
        tm = data.u16(74)
        train_m = ~val & ((tm >= 30) if a.filter30 else torch.ones_like(val))
        tr_idx = torch.nonzero(train_m).squeeze(1)
        va_idx = torch.nonzero(val).squeeze(1)
        if a.max_train:
            tr_idx = tr_idx[:a.max_train]
        vdata = data
        n_pos, n_train = len(data), len(tr_idx)
        dropped = int((~val).sum()) - len(tr_idx) if not a.max_train else None

        def parts(gen, epoch, skip=0):
            if skip == 0:
                yield 0, data, tr_idx[torch.randperm(len(tr_idx), generator=gen, device=dev)]
    else:
        import chunks
        croot = CHESS_DATA / "human" / "chunks" / a.chunks
        info = json.loads((croot / "chunks.json").read_text())
        vdata = chunks.load_part(croot / "val.prep", dev)
        va_idx = torch.arange(len(vdata), device=dev)
        files = sorted(croot.glob("chunk_*.prep"))
        if len(files) != len(info["chunks"]):
            sys.exit(f"{croot}: {len(files)} chunk files, chunks.json lists {len(info['chunks'])}")
        n_pos, n_train, dropped = info["positions"], info["train"], None  # filtered counts: per epoch, in the log

        def chunk_order(epoch):
            return torch.randperm(len(files), generator=torch.Generator().manual_seed(a.seed * 1000 + epoch)).tolist()

        def parts(gen, epoch, skip=0):
            """The chunks in a fresh order each epoch (seeded by --seed and the
            epoch), each shuffled inside; one chunk on the device at a time.
            skip: chunks already done (a resume): not loaded, gen not used."""
            for k, c in enumerate(chunk_order(epoch)):
                if k < skip:
                    continue
                d = chunks.load_part(files[c], dev)
                keep = (d.u16(74) >= 30) if a.filter30 else torch.ones(len(d), dtype=torch.bool, device=dev)
                idx = torch.nonzero(keep).squeeze(1)
                yield k, d, idx[torch.randperm(len(idx), generator=gen, device=dev)]
                del d, keep, idx
                if dev.type == "cuda":
                    torch.cuda.empty_cache()
    settings = {**vars(a), "positions": n_pos, "train": n_train, "val": len(va_idx),
                "train_dropped_by_filter": dropped,
                "val_games_share": "5% of games (hash of the Lichess id)", "planes": policy.PLANES,
                "policy": policy.POLICY}
    if not resume:
        (out / "settings.json").write_text(json.dumps(settings, indent=1))
    say(f"data: {n_pos:,} positions; train {n_train:,}{' (before the 30 s filter)' if a.chunks else ''}, "
        f"validation {len(va_idx):,} ({time.time() - t0:.0f} s)")

    model = policy.Net(a.blocks, a.filters, a.head, a.film).to(dev)
    say(f"model {a.blocks}x{a.filters}, {a.head} head{', FiLM' if a.film else ''}: {sum(p.numel() for p in model.parameters()):,} weights")
    opt = torch.optim.Adam(model.parameters(), lr=a.lr)
    gen = torch.Generator(device=dev).manual_seed(a.seed)
    best, bad, code, first, spent, partial = None, 0, 0, 1, 0.0, None
    if state:
        model.load_state_dict(state["model"])
        opt.load_state_dict(state["opt"])
        gen.set_state(state["gen"])
        torch.set_rng_state(state["rng"])
        best, bad, first, spent = state["best"], state["bad"], state["epoch"] + 1, state["seconds"]
        partial = state.get("partial")
    if resume:
        # Drop whatever an interrupted epoch left after the checkpoint.
        done = first - 1
        if (out / "epochs.jsonl").exists():
            keep = [l for l in (out / "epochs.jsonl").read_text().splitlines() if json.loads(l)["epoch"] <= done]
            (out / "epochs.jsonl").write_text("".join(l + "\n" for l in keep))
        for f in out.glob("epoch_*.pt"):
            if int(f.stem.split("_")[1]) > done:
                f.unlink()
        if best:
            (out / "best.pt").write_bytes((out / f"epoch_{best[0]:02d}.pt").read_bytes())
        elif (out / "best.pt").exists():
            (out / "best.pt").unlink()
        say(f"resumed after epoch {done}" + (f", chunk {partial['chunks_done']} of epoch {first}" if partial else "")
            + f" (best {best[0] if best else None}, {bad} without a new best, lr {opt.param_groups[0]['lr']:.3g})")
    gpu = None
    if not a.cpu:
        from train import GpuLog  # Phase 4's guard: nvidia-smi every 30 s, too_hot at 87 C
        legs = len(list(out.glob("gpu*.csv")))
        gpu = GpuLog(out / ("gpu.csv" if legs == 0 else f"gpu_resume{legs}.csv"))
        gpu.start()

    def status(st, msg=""):
        (out / "status.json").write_text(json.dumps({
            "state": st, "pid": os.getpid(), "epochs_done": epoch_done,
            "best_epoch": best[0] if best else None, "best_val_loss": best[1] if best else None,
            "epochs_without_new_best": bad, "patience": a.patience, "lr": opt.param_groups[0]["lr"],
            "epoch_cap": a.epochs, "chunks_done_in_next_epoch": chunks_done, "message": msg, "updated": time.strftime("%Y-%m-%d %H:%M:%S")}, indent=1))

    def checkpoint(epoch, finished, part=None):
        """epoch: the last finished epoch; part: how far into the next one."""
        tmp = out / "state.pt.tmp"
        torch.save({"epoch": epoch, "model": model.state_dict(), "opt": opt.state_dict(),
                    "gen": gen.get_state(), "rng": torch.get_rng_state(), "best": best, "bad": bad,
                    "seconds": spent + time.time() - t0, "finished": finished, "partial": part}, tmp)
        os.replace(tmp, out / "state.pt")

    def rule_hit():
        recs = [json.loads(l) for l in (out / "epochs.jsonl").read_text().splitlines()] \
            if (out / "epochs.jsonl").exists() else []
        return min_delta_stop(recs, a.min_delta, a.min_delta_after_cuts)

    epoch_done = first - 1
    chunks_done = partial["chunks_done"] if partial else 0
    if resume and added:
        say(f"added on resume: {added}")
    if a.min_delta > 0:
        say(f"min-improvement rule: stop after 2 epochs in a row improving val loss by under {a.min_delta}, "
            f"counted after {a.min_delta_after_cuts} lr cuts")
    if resume and not partial and rule_hit():  # the rule, checked on the logged history, has already ended it
        say(f"min-improvement rule: already met by the logged epochs: finished after epoch {epoch_done}")
        checkpoint(epoch_done, "min-improvement rule")
        first = a.epochs + 1
    status("running")
    if not a.cpu:
        say(f"stay-awake request {'set' if keep_awake(True) else 'NOT set'} (while training runs)")
    try:
        for epoch in range(first, a.epochs + 1):
            te = time.time()
            if gpu:
                gpu.max_temp = None
            total, steps, seen, before, hot_before = 0.0, 0, 0, 0.0, None
            if partial and partial["epoch"] == epoch:  # resumed mid-epoch: carry its sums on
                total, steps, seen, before, hot_before = (partial["total"], partial["steps"], partial["seen"],
                                                          partial["seconds"], partial["gpu_max"])
            skip = partial["chunks_done"] if partial and partial["epoch"] == epoch else 0
            partial, chunks_done = None, skip

            def hottest():
                t = [x for x in (hot_before, gpu.max_temp if gpu else None) if x is not None]
                return max(t) if t else None

            for k, data_p, perm in parts(gen, epoch, skip):
                for n, i in enumerate(range(0, len(perm), a.batch), 1):
                    if steps % 500 == 0 and not a.cpu:
                        wait_for_power(say)
                    if gpu and gpu.too_hot:
                        say(f"GPU reached 87 C: stopped in epoch {epoch} chunk {k + 1} "
                            f"(resume continues with chunk {k + 1})")
                        code = 3
                        break
                    if n % 200 == 0 and (out / "STOP").exists():
                        code = 5
                        break
                    j = perm[i:i + a.batch]
                    with torch.autocast("cuda", dtype=torch.bfloat16, enabled=not a.cpu):
                        y = model(policy.planes(data_p, j, a.clock))
                    loss = F.cross_entropy(y.float() + policy.legal_mask(data_p, j), data_p.u16(68, j))
                    opt.zero_grad(set_to_none=True)
                    loss.backward()
                    opt.step()
                    total += float(loss.detach())
                    steps += 1
                if code:
                    break
                seen += len(perm)
                chunks_done = k + 1
                checkpoint(epoch - 1, None, {"epoch": epoch, "chunks_done": k + 1, "total": total, "steps": steps,
                                             "seen": seen, "seconds": before + time.time() - te,
                                             "gpu_max": hottest()})
                if (out / "STOP").exists():
                    code = 5
                    break
            if code == 5:
                say(f"STOP: stopped in epoch {epoch} after {chunks_done} chunk(s) "
                    f"(resume continues with chunk {chunks_done + 1})")
                (out / "STOP").unlink(missing_ok=True)  # done: a resume mustn't see it again
            if code:
                break
            ev = evaluate(model, vdata, va_idx, a.clock)
            rec = {"epoch": epoch, "train_loss": total / max(steps, 1), "lr": opt.param_groups[0]["lr"],
                   "val": ev, "gpu_max_c": hottest(), "seconds": round(before + time.time() - te),
                   "positions_per_s": round(seen / max(before + time.time() - te, 1e-9)), "trained_positions": seen}
            with open(out / "epochs.jsonl", "a") as f:
                f.write(json.dumps(rec) + "\n")
            torch.save(model.state_dict(), out / f"epoch_{epoch:02d}.pt")
            bands = " ".join(f"{k}:{v['top1']:.3f}/{v['top3']:.3f}/{v['top5']:.3f}" for k, v in ev["bands"].items())
            t30 = ev["top1_30s_plus"]
            say(f"epoch {epoch}: train {rec['train_loss']:.4f} val {ev['loss']:.4f} top1/3/5 "
                f"{ev['top1']:.4f}/{ev['top3']:.4f}/{ev['top5']:.4f} | {bands} | >=30s top1 "
                f"{'-' if t30 is None else f'{t30:.4f}'} | GPU max {rec['gpu_max_c']} C | {rec['seconds']} s")
            if ev["top1"] > a.alarm_top1 or any(v["top1"] > a.alarm_top1 for v in ev["bands"].values()):
                (out / "ALARM.txt").write_text(f"epoch {epoch}: validation top-1 above {a.alarm_top1}: check for "
                                               "leakage before anything else\n")
                say("ALARM: validation top-1 above 65%: stopped, check for leakage")
                code = 2
                break
            if best is None or ev["loss"] < best[1]:
                best, bad = (epoch, ev["loss"]), 0
                torch.save(model.state_dict(), out / "best.pt")
            else:
                bad += 1
                for g in opt.param_groups:
                    g["lr"] *= 0.3
            finished = ("stopping rule" if bad >= a.patience else "min-improvement rule" if rule_hit()
                        else "epoch cap" if epoch == a.epochs else None)
            checkpoint(epoch, finished)
            epoch_done, chunks_done = epoch, 0
            if finished == "stopping rule":
                say(f"no new best for {bad} epochs: stopped")
                break
            if finished == "min-improvement rule":
                say(f"min-improvement rule: 2 epochs in a row under {a.min_delta} after the "
                    f"{a.min_delta_after_cuts} lr cuts: stopped")
                break
            if not finished and (out / "PAUSE").exists():
                say(f"PAUSE: paused after epoch {epoch} (resume: tools/human/train_ctl.py resume {a.name})")
                (out / "PAUSE").unlink(missing_ok=True)
                code = 4
                break
            status("running")
    except BaseException:
        status("crashed", "see train.log / the console; resume continues after the last checkpoint")
        raise
    finally:
        if gpu:
            gpu.stop.set()
        if not a.cpu:
            keep_awake(False)
    minutes = round((spent + time.time() - t0) / 60, 1)
    st = {0: "finished", 2: "alarm", 3: "stopped (GPU too hot)", 4: "paused", 5: "stopped"}[code]
    status(st)
    if code in (3, 4, 5):
        say(f"{st} after epoch {epoch_done}; best so far {best[0] if best else None}; {minutes} min in all")
        sys.exit(code)
    (out / "result.json").write_text(json.dumps({"best_epoch": best[0] if best else None,
                                                 "best_val_loss": best[1] if best else None, "exit": code,
                                                 "minutes": minutes}, indent=1))
    say(f"best epoch {best[0] if best else None} (val loss {best[1] if best else float('nan'):.4f}); "
        f"{minutes} min")
    sys.exit(code)


if __name__ == "__main__":
    main()
