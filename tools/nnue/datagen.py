"""Start, stop and watch NNUE data generation on this laptop (DESIGN.md,
Phase 4, "Running it on the laptop").

    python tools/nnue/datagen.py start  --run NAME --positions N [--threads 2] [--eval nnue]
    python tools/nnue/datagen.py status --run NAME
    python tools/nnue/datagen.py stop   --run NAME

The rules:
- Runs only when started here. Idle priority; at most 2 worker processes,
  each one single-threaded `datagen gen` on one shard.
- A shard is a fixed seed and number of games, written to .tmp and renamed
  when complete. Stopping loses at most the shards in progress; `start`
  again continues from the first missing shard with the run's own settings.
- Pauses (suspends the workers: no CPU, nothing lost) and resumes by itself:
    on battery; other apps above 30% CPU for a minute; our positions/s
    below 80% of the run's sustained level for 3 minutes, or Windows'
    "% Processor Performance" below 50% (throttling: the CPU temperature
    can't be read without administrator rights).
- Keeps the laptop from sleeping only while workers are running.

Each run lives in chess-data/nnue/data/<run>/ (PLY_DATA overrides
chess-data's location), with a copy of the datagen binary, its sha256 and
the engine commit in run.json, and status.json updated every few seconds.
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
from collections import deque
from pathlib import Path

import psutil

ROOT = Path(__file__).resolve().parents[2]
DATA = Path(os.environ.get("PLY_DATA", ROOT.parent / "chess-data")) / "nnue" / "data"
MAX_THREADS = 2
POLL_S = 5
RECORD_BYTES = 32

OTHER_CPU_LIMIT = 30.0    # % of the whole CPU, other processes
OTHER_CPU_SECONDS = 60
OTHER_CPU_RESUME = 20.0   # resume below this for OTHER_CPU_SECONDS
RATE_FLOOR = 0.80         # of the sustained rate ...
RATE_SECONDS = 180        # ... for this long
RATE_WARMUP_S = 600       # running time before the sustained rate is trusted
PERF_FLOOR = 50.0         # % Processor Performance
COOLDOWN_S = 300          # pause length after a throttling pause
PERF_EVERY_S = 30

CREATE_NO_WINDOW = 0x08000000
DETACHED_PROCESS = 0x00000008
IDLE_PRIORITY_CLASS = 0x00000040


def run_dir(name: str) -> Path:
    if not name or any(c in name for c in r'\/:*?"<>|') or name.startswith("."):
        sys.exit(f"bad run name: {name!r}")
    return DATA / name


def read_json(path: Path, default=None):
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return default


def write_json(path: Path, data, tries: int = 20) -> None:
    """Writes through a temporary file and a rename. On Windows the rename
    fails while another process has the file open (a `status` call
    reading it: that crashed the 8M run, 2026-12-17), so it retries for
    about 2 s before giving up."""
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(json.dumps(data, indent=2) + "\n")
    for i in range(tries):
        try:
            os.replace(tmp, path)
            return
        except PermissionError:
            if i == tries - 1:
                raise
            time.sleep(0.1)


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def find_datagen() -> Path:
    for name in ("datagen.exe", "datagen"):
        p = ROOT / "build" / "engine" / name
        if p.exists():
            return p
    sys.exit("datagen isn't built: python tools/run_idle.py cmake --build build -j 2 --target datagen")


def shard_name(i: int) -> str:
    return f"shard_{i:05d}.bin"


# ---------------------------------------------------------------- progress

class Progress:
    """Positions done: complete shards (their .json) plus records already
    flushed to shards in progress (.tmp grows after every game)."""

    def __init__(self, d: Path):
        self.d = d

    def complete(self) -> dict[int, int]:
        done = {}
        for j in self.d.glob("shard_*.bin.json"):
            i = int(j.name[6:11])
            info = read_json(j)
            if info is not None and (self.d / shard_name(i)).exists():
                done[i] = int(info["positions"])
        return done

    def in_progress(self) -> int:
        # The size through an open handle: Windows' directory entry (what
        # stat() reads) lags while datagen still has the file open.
        n = 0
        for p in self.d.glob("shard_*.bin.tmp"):
            try:
                with open(p, "rb") as f:
                    n += os.fstat(f.fileno()).st_size // RECORD_BYTES
            except OSError:
                pass  # renamed or removed meanwhile
        return n


class Monitor:
    """The pause rules, fed one sample every POLL_S seconds. Pure: no system
    calls, so the tests drive it with made-up samples."""

    def __init__(self):
        self.reason: str | None = None
        self.resume_at = 0.0
        self.other_high_since: float | None = None
        self.other_low_since: float | None = None
        self.samples: deque[tuple[float, int]] = deque()  # (t, positions) while running
        self.running_s = 0.0
        self.sustained = 0.0
        self.last_t: float | None = None

    def rate(self, now: float, window: float) -> float | None:
        """Positions per second over the last `window` seconds of running."""
        pts = [(t, n) for t, n in self.samples if t >= now - window]
        if len(pts) < 2 or pts[-1][0] - pts[0][0] < window * 0.8:
            return None
        return (pts[-1][1] - pts[0][1]) / (pts[-1][0] - pts[0][0])

    def step(self, now: float, on_battery: bool, other_cpu: float,
             positions: int, perf: float | None, full: bool = True) -> str | None:
        """Returns the pause reason, or None to run. `full`: every worker
        slot busy; the rate is only compared at full load (the last shards
        of a run run alone)."""
        running = self.reason is None
        if not full:
            self.samples.clear()
        elif running and self.last_t is not None:
            self.running_s += now - self.last_t
            self.samples.append((now, positions))
            while self.samples and self.samples[0][0] < now - 900:
                self.samples.popleft()
        self.last_t = now

        if on_battery:
            return self._pause("on battery", now)
        if self.reason == "on battery":
            self._resume()

        # Other apps' load: pause after a minute above the limit, resume
        # after a minute below the lower one.
        if other_cpu > OTHER_CPU_LIMIT:
            self.other_low_since = None
            if self.other_high_since is None:
                self.other_high_since = now
            if now - self.other_high_since >= OTHER_CPU_SECONDS:
                return self._pause("other apps are using the CPU", now)
        else:
            self.other_high_since = None
        if self.reason == "other apps are using the CPU":
            if other_cpu < OTHER_CPU_RESUME:
                if self.other_low_since is None:
                    self.other_low_since = now
                if now - self.other_low_since >= OTHER_CPU_SECONDS:
                    self._resume()
            else:
                self.other_low_since = None
            if self.reason:
                return self.reason

        # Throttling: a pause of COOLDOWN_S, then try again.
        if self.reason and self.reason.startswith("CPU throttling"):
            if now < self.resume_at:
                return self.reason
            self._resume()
        if perf is not None and perf < PERF_FLOOR:
            return self._pause(f"CPU throttling (performance {perf:.0f}%)", now, COOLDOWN_S)
        r10 = self.rate(now, 600)
        if r10 is not None and self.running_s >= RATE_WARMUP_S:
            self.sustained = max(self.sustained, r10)
        r3 = self.rate(now, RATE_SECONDS)
        if r3 is not None and self.sustained > 0 and self.running_s >= RATE_WARMUP_S:
            if r3 < RATE_FLOOR * self.sustained:  # r3 covers the 3 minutes
                return self._pause("CPU throttling (positions/s down)", now, COOLDOWN_S)
        return self.reason

    def _pause(self, reason: str, now: float, cooldown: float = 0) -> str:
        if self.reason != reason:
            self.reason = reason
            self.resume_at = now + cooldown
            # The rate before a pause isn't comparable with the rate after.
            self.samples.clear()
        return reason

    def _resume(self) -> None:
        self.reason = None
        self.other_low_since = None
        self.other_high_since = None


def eta_seconds(target: int, done: int, rate: float | None) -> float | None:
    if not rate or rate <= 0:
        return None
    return max(0, target - done) / rate


def fmt_duration(s: float | None) -> str:
    if s is None:
        return "unknown"
    s = int(s)
    return f"{s // 3600}h {s // 60 % 60:02d}m" if s >= 3600 else f"{s // 60}m {s % 60:02d}s"


# ---------------------------------------------------------------- system

def on_battery() -> bool:
    b = psutil.sensors_battery()
    return b is not None and not b.power_plugged


def processor_performance() -> float | None:
    """Windows' "% Processor Performance" (100 = base clock), or None."""
    try:
        out = subprocess.run(
            ["typeperf", r"\Processor Information(_Total)\% Processor Performance", "-sc", "1"],
            capture_output=True, text=True, timeout=20, creationflags=CREATE_NO_WINDOW).stdout
        line = [l for l in out.splitlines() if l.startswith('"') and "," in l][-1]
        return float(line.split(",")[1].strip('"'))
    except Exception:
        return None


def keep_awake(on: bool) -> None:
    if os.name == "nt":
        ES_CONTINUOUS, ES_SYSTEM_REQUIRED = 0x80000000, 0x00000001
        ctypes.windll.kernel32.SetThreadExecutionState(
            ES_CONTINUOUS | (ES_SYSTEM_REQUIRED if on else 0))


# ---------------------------------------------------------------- supervisor

def supervise(d: Path) -> None:
    psutil.Process().nice(psutil.IDLE_PRIORITY_CLASS if os.name == "nt" else 19)
    cfg = read_json(d / "run.json")
    target, threads = cfg["positions"], min(cfg["threads"], MAX_THREADS)
    stop_flag = d / "STOP"
    progress = Progress(d)
    monitor = Monitor()
    workers: dict[int, psutil.Popen] = {}
    me = psutil.Process()
    cpu_count = psutil.cpu_count() or 1
    psutil.cpu_percent(None)
    perf, perf_at = None, 0.0
    started = time.time()
    paused_for = None
    awake = False
    log = open(d / "supervisor.log", "a", buffering=1)

    def say(msg: str) -> None:
        log.write(time.strftime("%Y-%m-%d %H:%M:%S ") + msg + "\n")

    say(f"start: target {target}, {threads} workers")
    for t in d.glob("shard_*.bin.tmp"):  # left by an earlier stop: redo them
        t.unlink()

    def ours_cpu() -> float:
        total = 0.0
        for p in [me, *workers.values()]:
            try:
                total += p.cpu_percent(None)
            except psutil.Error:
                pass
        return total / cpu_count

    me.cpu_percent(None)
    state = "running"
    try:
        while True:
            now = time.time()
            if stop_flag.exists():
                state = "stopped"
                break
            # Finished workers.
            for i, p in list(workers.items()):
                if p.poll() is not None:
                    del workers[i]
                    if p.returncode != 0 or not (d / shard_name(i)).exists():
                        say(f"shard {i} failed (exit {p.returncode}); stopping")
                        state = "failed"
                        raise SystemExit
                    err = d / f"shard_{i:05d}.err"
                    if err.exists() and err.stat().st_size == 0:
                        err.unlink()
                    say(f"shard {i} done")
            done = progress.complete()
            positions = sum(done.values()) + progress.in_progress()
            if not workers and sum(done.values()) >= target:
                state = "done"
                break

            # New shards while there is room and the target isn't covered
            # (before the rules, so a shard ending isn't seen as a worker
            # short: that reset the rate every few minutes in the pilot).
            per_shard = (sum(done.values()) / len(done)) if done else cfg["games_per_shard"] * 60
            if not paused_for:
                i = 0
                while len(workers) < threads:
                    expected = sum(done.values()) + per_shard * len(workers)
                    if expected >= target:
                        break
                    while i in done or i in workers:
                        i += 1
                    workers[i] = start_worker(d, cfg, i)
                    workers[i].cpu_percent(None)
                    say(f"shard {i} started (seed {cfg['seed'] * 1_000_000 + i})")

            if now - perf_at >= PERF_EVERY_S:
                perf, perf_at = processor_performance(), now
            total = psutil.cpu_percent(None)
            other = max(0.0, total - ours_cpu())
            reason = monitor.step(now, on_battery(), other, positions,
                                  perf if workers and not paused_for else None,
                                  full=len(workers) == threads)

            if reason and not paused_for:  # new workers included
                signal_workers(workers, "suspend")
                say(f"paused: {reason}")
            elif not reason and paused_for:
                signal_workers(workers, "resume")
                say("resumed")
            paused_for = reason

            run_now = bool(workers) and not paused_for
            if run_now != awake:
                keep_awake(run_now)
                awake = run_now

            rate = monitor.rate(now, 600)
            try:
                write_json(d / "status.json", {
                    "state": "paused" if paused_for else "running",
                    "reason": paused_for,
                    "positions": positions,
                    "target": target,
                    "shards_done": len(done),
                    "workers": len(workers),
                    "positions_per_hour_10min": round(rate * 3600) if rate else None,
                    "eta_s": eta_seconds(target, positions, rate),
                    "other_cpu_percent": round(other, 1),
                    "processor_performance": round(perf) if perf is not None else None,
                    "on_battery": on_battery(),
                    "pid": os.getpid(),
                    "started": started,
                    "updated": now,
                })
            except OSError as e:  # never stop the run for a status file
                say(f"status not written: {e!r}")
            time.sleep(POLL_S)
    except SystemExit:
        pass
    except BaseException as e:  # anything else: say so in the log and status
        state = "crashed"
        say(f"crashed: {e!r} (traceback in supervisor.err)")
        raise
    finally:
        for p in workers.values():
            try:
                p.resume()
                p.kill()
                p.wait(10)
            except psutil.Error:
                pass
        for t in d.glob("shard_*.bin.tmp"):
            try:
                t.unlink()
            except OSError:
                pass
        keep_awake(False)
        st = read_json(d / "status.json", {}) or {}
        done = progress.complete()
        st.update(state=state, reason=None, workers=0, updated=time.time(),
                  positions=sum(done.values()), shards_done=len(done))
        try:
            write_json(d / "status.json", st)
        except OSError as e:
            say(f"final status not written: {e!r}")
        stop_flag.unlink(missing_ok=True)
        say(f"exit: {state}, {sum(done.values())} positions in {len(done)} shards")


def signal_workers(workers: dict, action: str) -> None:
    """Suspends or resumes every worker. One that has just exited (its
    shard finished between the poll and now) is skipped: the next poll
    collects it. (Before this, that race crashed the supervisor: the 8M
    run, 2026-12-17.)"""
    for p in workers.values():
        try:
            getattr(p, action)()
        except psutil.NoSuchProcess:
            pass


def start_worker(d: Path, cfg: dict, i: int) -> psutil.Popen:
    args = [str(d / cfg["binary"]), "gen", "--out", str(d / shard_name(i)),
            "--seed", str(cfg["seed"] * 1_000_000 + i), "--games", str(cfg["games_per_shard"]),
            "--nodes", str(cfg["nodes"]), "--hard-mult", str(cfg["hard_mult"]),
            "--hash", str(cfg["hash_mb"])]
    if cfg.get("eval", "classic") != "classic":  # runs from before --eval have no key, and binaries without it
        args += ["--eval", cfg["eval"]]
    flags = (CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS) if os.name == "nt" else 0
    return psutil.Popen(args, stdout=subprocess.DEVNULL, stderr=open(d / f"shard_{i:05d}.err", "w"),
                        creationflags=flags)


# ---------------------------------------------------------------- commands

def supervisor_alive(d: Path) -> psutil.Process | None:
    st = read_json(d / "status.json", {}) or {}
    pid = st.get("pid")
    if not pid or st.get("state") not in ("running", "paused", "starting"):
        return None
    try:
        p = psutil.Process(pid)
        if "datagen.py" in " ".join(p.cmdline()):
            return p
    except psutil.Error:
        pass
    return None


LOCK = "run.lock"


def _datagen_process(pid: int) -> bool:
    try:
        return "datagen.py" in " ".join(psutil.Process(pid).cmdline())
    except (psutil.Error, OSError):
        return False


def acquire_lock(d: Path) -> bool:
    """One run per folder (LOG.md, 2026-12-19). run.lock is created atomically
    (O_EXCL) and holds the PID of the process that owns the run: `start`,
    then the supervisor it launches. False if a live datagen process holds
    it; a lock whose process is gone (or isn't this runner) is taken over.
    tools/when_plugged_in.sh reads the same file."""
    path = d / LOCK
    for _ in range(2):
        try:
            fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        except FileExistsError:
            try:
                holder = int(path.read_text().strip() or 0)
            except (OSError, ValueError):
                holder = 0
            if holder and holder != os.getpid() and _datagen_process(holder):
                return False
            path.unlink(missing_ok=True)  # stale
            continue
        with os.fdopen(fd, "w") as f:
            f.write(str(os.getpid()))
        return True
    return False


def hand_lock_to(d: Path, pid: int) -> None:
    (d / LOCK).write_text(str(pid))


def release_lock(d: Path) -> None:
    """Removes the lock only if this process holds it."""
    path = d / LOCK
    try:
        if int(path.read_text().strip() or 0) == os.getpid():
            path.unlink()
    except (OSError, ValueError):
        pass


def cmd_start(a) -> None:
    d = run_dir(a.run)
    # Refuse before touching anything when the run is active.
    if d.exists() and (supervisor_alive(d) or not acquire_lock(d)):
        sys.exit(f"{a.run} is already running: python tools/nnue/datagen.py status --run {a.run}")
    d.mkdir(parents=True, exist_ok=True)
    if not (d / LOCK).exists() and not acquire_lock(d):  # a new run's folder
        sys.exit(f"{a.run} is already running: python tools/nnue/datagen.py status --run {a.run}")
    try:
        _start(a, d)
    except BaseException:
        release_lock(d)
        raise


def _start(a, d: Path) -> None:
    if on_battery():
        sys.exit("on battery: plug the laptop in first")
    if a.threads > MAX_THREADS:
        sys.exit(f"at most {MAX_THREADS} threads")
    cfg = read_json(d / "run.json")
    if cfg is None and not a.positions:
        sys.exit("--positions is needed for a new run")
    if cfg is None:
        src = find_datagen()
        binary = "datagen" + src.suffix
        shutil.copy2(src, d / binary)
        commit = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"],
                                capture_output=True, text=True).stdout.strip()
        dirty = subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain", "engine"],
                               capture_output=True, text=True).stdout.strip()
        cfg = {"positions": a.positions, "threads": a.threads, "seed": a.seed,
               "games_per_shard": a.games_per_shard, "nodes": a.nodes,
               "hard_mult": a.hard_mult, "hash_mb": a.hash_mb, "eval": a.eval, "binary": binary,
               "binary_sha256": sha256(d / binary), "engine_commit": commit,
               "engine_dirty": bool(dirty), "created": time.strftime("%Y-%m-%d %H:%M:%S")}
        write_json(d / "run.json", cfg)
    else:
        if sha256(d / cfg["binary"]) != cfg["binary_sha256"]:
            sys.exit("the run's datagen binary changed: refusing to mix data")
        # Settings are the run's own; only the target and threads may change.
        cfg["positions"] = a.positions or cfg["positions"]
        cfg["threads"] = a.threads
        write_json(d / "run.json", cfg)
    write_json(d / "status.json", {"state": "starting", "pid": None, "updated": time.time()})
    (d / "STOP").unlink(missing_ok=True)
    flags = (DETACHED_PROCESS | IDLE_PRIORITY_CLASS | 0x00000200) if os.name == "nt" else 0
    pyw = Path(sys.executable)
    p = subprocess.Popen([str(pyw), str(Path(__file__).resolve()), "_supervise", "--run", a.run],
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=open(d / "supervisor.err", "a"), creationflags=flags,
                         close_fds=True)
    hand_lock_to(d, p.pid)  # the supervisor owns the run (and the lock) from here
    # When a run last started here: tools/when_plugged_in.sh cancels a job
    # scheduled before it.
    (d / ".last_start").touch()
    st = read_json(d / "status.json", {})
    st["pid"] = p.pid
    write_json(d / "status.json", st)
    print(f"started {a.run}: {cfg['positions']} positions, {cfg['threads']} workers, Idle priority")
    print(f"  data:   {d}")
    print(f"  status: python tools/nnue/datagen.py status --run {a.run}")
    print(f"  stop:   python tools/nnue/datagen.py stop --run {a.run}")


def cmd_status(a) -> None:
    d = run_dir(a.run)
    cfg = read_json(d / "run.json")
    if cfg is None:
        sys.exit(f"no run {a.run} in {DATA}")
    st = read_json(d / "status.json", {}) or {}
    alive = supervisor_alive(d)
    done = Progress(d).complete()
    state = st.get("state", "stopped")
    if state in ("running", "paused", "starting") and not alive:
        state = "stopped (supervisor not running)"
    positions = max(st.get("positions", 0), sum(done.values())) if alive else sum(done.values())
    target = cfg["positions"]
    pct = 100 * positions / target if target else 0
    print(f"run {a.run}: {state}" + (f" - {st['reason']}" if alive and st.get("reason") else ""))
    print(f"  positions {positions:,} of {target:,} ({pct:.1f}%), shards done {len(done)}")
    if alive:
        rate = st.get("positions_per_hour_10min")
        print(f"  rate (last 10 min): {f'{rate:,}/hour' if rate else 'measuring'}"
              f", ETA {fmt_duration(st.get('eta_s'))}")
        print(f"  workers {st.get('workers')}, other apps {st.get('other_cpu_percent')}% CPU, "
              f"processor performance {st.get('processor_performance')}%, "
              f"{'on battery' if st.get('on_battery') else 'plugged in'}")
    print(f"  settings: {cfg.get('eval', 'classic')} eval, {cfg['nodes']} nodes/move, {cfg['games_per_shard']} games/shard, "
          f"engine {cfg['engine_commit'][:8]}{' (uncommitted changes)' if cfg.get('engine_dirty') else ''}")


def cmd_stop(a) -> None:
    d = run_dir(a.run)
    p = supervisor_alive(d)
    if not p:
        print(f"{a.run} isn't running")
        return
    (d / "STOP").touch()
    try:
        p.wait(60)
    except psutil.TimeoutExpired:
        for c in p.children(recursive=True):
            c.kill()
        p.kill()
    print(f"stopped {a.run}; complete shards kept")
    cmd_status(a)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("start")
    s.add_argument("--run", required=True)
    s.add_argument("--positions", type=int, default=0)
    s.add_argument("--threads", type=int, default=MAX_THREADS)
    s.add_argument("--seed", type=int, default=1, help="new runs only")
    s.add_argument("--games-per-shard", type=int, default=250, help="new runs only")
    s.add_argument("--nodes", type=int, default=5000, help="new runs only")
    s.add_argument("--hard-mult", type=int, default=1, help="new runs only")
    s.add_argument("--hash-mb", type=int, default=16, help="new runs only")
    s.add_argument("--eval", choices=("classic", "nnue"), default="classic",
                   help="new runs only: the search's eval (nnue: the datagen binary's embedded net)")
    for name in ("status", "stop", "_supervise"):
        sub.add_parser(name).add_argument("--run", required=True)
    a = ap.parse_args()
    if a.cmd == "start":
        cmd_start(a)
    elif a.cmd == "status":
        cmd_status(a)
    elif a.cmd == "stop":
        cmd_stop(a)
    else:
        d = run_dir(a.run)
        try:
            supervise(d)
        finally:
            release_lock(d)


if __name__ == "__main__":
    main()
