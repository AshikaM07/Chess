"""One match or run per folder (LOG.md, 2026-12-19): tools/sprt.sh's lock,
the datagen runner's lock, and tools/when_plugged_in.sh cancelling itself.
No engine or match is started: the scripts stop at the lock, at a usage
error, or run a harmless command."""
import argparse
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

import pytest

import datagen

TOOLS = Path(__file__).resolve().parents[1]
GIT_BASH = Path(r"C:\Program Files\Git\bin\bash.exe")
# Not Windows' System32 bash.exe (WSL).
BASH = str(GIT_BASH) if os.name == "nt" and GIT_BASH.exists() else shutil.which("bash")
pytestmark = pytest.mark.skipif(BASH is None, reason="no bash")


def bash(args, cwd, env=None, timeout=60):
    e = dict(os.environ, SPRT_ALLOW_BATTERY="1", **(env or {}))
    return subprocess.run([BASH, *args], cwd=cwd, env=e, capture_output=True, text=True, timeout=timeout)


@pytest.fixture
def live_bash_pid():
    """A sleeping bash and its PID as bash sees it (MSYS's on Windows)."""
    p = subprocess.Popen([BASH, "-c", "echo $$; exec sleep 60"], stdout=subprocess.PIPE, text=True)
    pid = p.stdout.readline().strip()
    yield pid
    p.kill()
    p.wait()


def files(d: Path):
    return sorted(str(p.relative_to(d)) for p in d.rglob("*"))


def test_sprt_refuses_beside_a_running_match(tmp_path, live_bash_pid):
    (tmp_path / ".sprt.lock").mkdir()
    (tmp_path / ".sprt.lock" / "pid").write_text(live_bash_pid)
    (tmp_path / "config.json").write_text("{}")
    (tmp_path / "sprt_games.pgn").write_text("[Event \"x\"]\n")
    before = {p: p.read_bytes() for p in tmp_path.rglob("*") if p.is_file()}
    r = bash([str(TOOLS / "sprt.sh"), "new.exe", "base.exe"], tmp_path)
    assert r.returncode == 3, r.stderr
    assert "already running" in r.stderr
    # Nothing moved, created or changed.
    assert {p: p.read_bytes() for p in tmp_path.rglob("*") if p.is_file()} == before


def test_sprt_takes_over_a_stale_lock_and_releases_it(tmp_path):
    (tmp_path / ".sprt.lock").mkdir()
    (tmp_path / ".sprt.lock" / "pid").write_text("999999")
    r = bash([str(TOOLS / "sprt.sh")], tmp_path)  # no engines: stops at the usage error
    assert r.returncode != 0 and "usage" in r.stderr
    assert "stale lock" in r.stderr
    assert not (tmp_path / ".sprt.lock").exists()


@pytest.fixture
def fake_runner():
    """A live process whose command line names datagen.py, as the runner's does."""
    p = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)", "datagen.py"])
    yield p.pid
    p.kill()
    p.wait()


def test_datagen_lock(tmp_path, fake_runner):
    assert datagen.acquire_lock(tmp_path)
    assert (tmp_path / "run.lock").read_text() == str(os.getpid())
    datagen.release_lock(tmp_path)
    assert not (tmp_path / "run.lock").exists()

    (tmp_path / "run.lock").write_text(str(fake_runner))
    assert not datagen.acquire_lock(tmp_path)          # held by a live runner
    datagen.release_lock(tmp_path)                      # not ours: kept
    assert (tmp_path / "run.lock").read_text() == str(fake_runner)

    (tmp_path / "run.lock").write_text("999999")       # its process is gone
    assert datagen.acquire_lock(tmp_path)


def test_datagen_start_refuses_without_touching_files(tmp_path, monkeypatch, fake_runner):
    monkeypatch.setattr(datagen, "DATA", tmp_path)
    run = tmp_path / "main"
    run.mkdir()
    (run / "run.lock").write_text(str(fake_runner))
    (run / "run.json").write_text("{}")
    before = {p: p.read_bytes() for p in run.rglob("*") if p.is_file()}
    with pytest.raises(SystemExit, match="already running"):
        datagen.cmd_start(argparse.Namespace(run="main", positions=0, threads=2))
    assert {p: p.read_bytes() for p in run.rglob("*") if p.is_file()} == before


def waiter(d: Path, env=None):
    return bash([str(TOOLS / "when_plugged_in.sh"), str(d), "touch", "started"], d,
                env={"PLUGGED_POLL_S": "1", **(env or {})}, timeout=120)


def test_waiter_cancels_beside_a_running_match(tmp_path, live_bash_pid):
    (tmp_path / ".sprt.lock").mkdir()
    (tmp_path / ".sprt.lock" / "pid").write_text(live_bash_pid)
    r = waiter(tmp_path)
    assert r.returncode == 0 and "cancelled" in r.stdout, r.stdout + r.stderr
    assert not (tmp_path / "started").exists()


def test_waiter_cancels_after_a_start_by_hand(tmp_path):
    # Scheduled an hour ago; a match started here since (and may be over).
    (tmp_path / ".last_start").write_text("")
    r = waiter(tmp_path, {"PLUGGED_SCHEDULED": str(int(time.time()) - 3600)})
    assert r.returncode == 0 and "was started here" in r.stdout, r.stdout + r.stderr
    assert not (tmp_path / "started").exists()


@pytest.mark.skipif(os.name == "nt", reason="needs mains power on Windows (power_check.ps1)")
def test_waiter_starts_when_nothing_else_did(tmp_path):
    (tmp_path / ".last_start").write_text("")  # an older start: before the job
    os.utime(tmp_path / ".last_start", (time.time() - 7200,) * 2)
    r = waiter(tmp_path)
    assert r.returncode == 0 and "starting" in r.stdout, r.stdout + r.stderr
    assert (tmp_path / "started").exists()
