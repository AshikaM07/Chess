"""The runner's pause rules (tools/nnue/datagen.py's Monitor), driven by
made-up samples: no engine, no CPU."""
import sys

import psutil

import datagen as dg


def feed(m, seconds, rate, start_t=0.0, start_pos=0, step=5, **kw):
    """Run the monitor for `seconds` at `rate` positions/s; returns the
    last reason, the end time and positions."""
    t, pos, reason = start_t, start_pos, None
    args = dict(on_battery=False, other_cpu=5.0, perf=100.0)
    args.update(kw)
    while t < start_t + seconds:
        reason = m.step(t, positions=int(pos), **args)
        t += step
        if reason is None:
            pos += rate * step
    return reason, t, pos


def test_runs_when_all_is_well():
    m = dg.Monitor()
    reason, _, _ = feed(m, 3600, 70)
    assert reason is None


def test_battery_pauses_and_plugging_in_resumes():
    m = dg.Monitor()
    assert m.step(0, True, 5.0, 0, 100.0) == "on battery"
    assert m.step(5, False, 5.0, 0, 100.0) is None


def test_other_apps_pause_after_a_minute_and_resume_after_a_quiet_minute():
    m = dg.Monitor()
    reason, t, pos = feed(m, 55, 70, other_cpu=50.0)
    assert reason is None  # under a minute: keep going
    reason, t, pos = feed(m, 10, 70, t, pos, other_cpu=50.0)
    assert reason == "other apps are using the CPU"
    reason, t, pos = feed(m, 120, 70, t, pos, other_cpu=25.0)  # above the resume level
    assert reason == "other apps are using the CPU"
    reason, t, pos = feed(m, 65, 70, t, pos, other_cpu=10.0)
    assert reason is None


def test_a_short_spike_doesnt_pause():
    m = dg.Monitor()
    reason, t, pos = feed(m, 30, 70, other_cpu=90.0)
    reason, t, pos = feed(m, 300, 70, t, pos)
    assert reason is None


def test_low_processor_performance_pauses_for_the_cooldown():
    m = dg.Monitor()
    assert m.step(0, False, 5.0, 0, 40.0).startswith("CPU throttling")
    reason, t, pos = feed(m, dg.COOLDOWN_S - 10, 70, 5)
    assert reason.startswith("CPU throttling")
    reason, _, _ = feed(m, 20, 70, t, pos)
    assert reason is None


def test_falling_rate_pauses_only_after_warmup_and_at_full_load():
    m = dg.Monitor()
    reason, t, pos = feed(m, 300, 70)
    reason, t, pos = feed(m, 300, 30, t, pos)  # slow, but still warming up
    assert reason is None
    m = dg.Monitor()
    reason, t, pos = feed(m, 1200, 70)
    reason, t, pos = feed(m, 300, 30, t, pos, full=False)  # one worker left
    assert reason is None
    reason, t, pos = feed(m, 240, 30, t, pos)
    assert reason == "CPU throttling (positions/s down)"


def test_a_small_dip_doesnt_pause():
    m = dg.Monitor()
    reason, t, pos = feed(m, 1200, 70)
    reason, t, pos = feed(m, 600, 60, t, pos)  # 86%: above the 80% floor
    assert reason is None


def test_eta_and_durations():
    assert dg.eta_seconds(100_000, 40_000, 20.0) == 3000
    assert dg.eta_seconds(100, 0, None) is None
    assert dg.fmt_duration(3000) == "50m 00s"
    assert dg.fmt_duration(3 * 3600 + 120) == "3h 02m"
    assert dg.fmt_duration(None) == "unknown"


def test_pausing_a_worker_that_just_exited_doesnt_crash():
    p = psutil.Popen([sys.executable, "-c", "pass"])
    p.wait(30)
    live = psutil.Popen([sys.executable, "-c", "import time; time.sleep(30)"])
    try:
        # A signal is delivered asynchronously on Linux: the status can read
        # "running" for a moment after SIGSTOP (seen once on CI), so wait
        # up to 5 s for it to change.
        def status_becomes(want_stopped):
            import time
            for _ in range(100):
                if (live.status() == psutil.STATUS_STOPPED) == want_stopped:
                    return True
                time.sleep(0.05)
            return False
        dg.signal_workers({0: p, 1: live}, "suspend")
        assert status_becomes(True)
        dg.signal_workers({0: p, 1: live}, "resume")
        assert status_becomes(False)
    finally:
        live.kill()


def test_status_write_waits_for_a_reader(tmp_path):
    import os
    import threading
    path = tmp_path / "status.json"
    dg.write_json(path, {"n": 1})
    f = open(path)  # a reader holding the file: the rename can't replace it on Windows
    threading.Timer(0.5, f.close).start()
    dg.write_json(path, {"n": 2})
    assert dg.read_json(path) == {"n": 2}
    if os.name == "nt":  # held for good: it gives up with the error (the supervisor logs it)
        with open(path):
            try:
                dg.write_json(path, {"n": 3}, tries=3)
                raised = False
            except PermissionError:
                raised = True
        assert raised


def _worker_args(monkeypatch, tmp_path, cfg):
    seen = {}

    class FakePopen:
        def __init__(self, args, **kw):
            seen["args"] = args

    monkeypatch.setattr(dg.psutil, "Popen", FakePopen)
    dg.start_worker(tmp_path, cfg, 3)
    return seen["args"]


BASE_CFG = {"binary": "datagen.exe", "seed": 2, "games_per_shard": 250, "nodes": 5000,
            "hard_mult": 1, "hash_mb": 16}


def test_workers_of_a_run_from_before_eval_get_no_eval_flag(monkeypatch, tmp_path):
    # The "main" run's binary predates --eval and would refuse it.
    args = _worker_args(monkeypatch, tmp_path, dict(BASE_CFG))
    assert "--eval" not in args
    assert args[args.index("--seed") + 1] == str(2 * 1_000_000 + 3)
    args = _worker_args(monkeypatch, tmp_path, dict(BASE_CFG, eval="classic"))
    assert "--eval" not in args


def test_workers_of_an_nnue_run_search_with_the_net(monkeypatch, tmp_path):
    args = _worker_args(monkeypatch, tmp_path, dict(BASE_CFG, eval="nnue"))
    assert args[args.index("--eval") + 1] == "nnue"
