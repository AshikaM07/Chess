"""fetch.py with a local file:// "server" (no network): ranged chunks equal
the file, a rerun continues without downloading again, --limit is never
passed, the extract pipe reads a partial .zst, and the battery pause."""
import importlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_extract  # noqa: E402  (the synthetic games)

ZSTD = shutil.which("zstd") or shutil.which("zstd", path="C:/msys64/ucrt64/bin")


@pytest.fixture
def fetch(tmp_path, monkeypatch):
    server = tmp_path / "server"
    server.mkdir()
    monkeypatch.setenv("PLY_DATA", str(tmp_path / "data"))
    monkeypatch.setenv("PLY_LICHESS_URL", server.as_uri())
    import fetch as f
    f = importlib.reload(f)
    f.SERVER = server
    return f


def test_ranges_resume_and_limit(fetch):
    data = os.urandom(10_000)
    (fetch.SERVER / fetch.file_name("2026-10")).write_bytes(data)
    calls = []
    power = lambda say: calls.append(1)  # noqa: E731
    assert fetch.download("2026-10", 4_000, 1_500, say=lambda m: None, power=power) == 4_000
    assert len(calls) == 3  # 1500 + 1500 + 1000
    part = fetch.part_path("2026-10")
    assert part.read_bytes() == data[:4_000]
    # A rerun with a higher limit only fetches the rest.
    calls.clear()
    assert fetch.download("2026-10", 20_000, 5_000, say=lambda m: None, power=power) == 10_000
    assert len(calls) == 2
    assert part.read_bytes() == data


def test_battery_pause():
    import fetch as f
    states = iter([True, True, False])
    said, slept = [], []
    f.wait_for_power(say=said.append, sleep=slept.append, check=lambda: next(states))
    assert len(slept) == 2 and len(said) == 2


@pytest.mark.skipif(ZSTD is None or test_extract.EXE is None, reason="zstd or human_extract missing")
def test_extract_reads_a_partial_download(fetch, monkeypatch):
    monkeypatch.setenv("PLY_ZSTD", ZSTD)
    monkeypatch.setenv("PLY_HUMAN_EXTRACT", str(test_extract.EXE))
    pgn = fetch.SERVER / "games.pgn"
    pgn.write_bytes(test_extract.stream(4000))  # about 4 MB: many zstd blocks
    subprocess.run([ZSTD, "-q", "-1", str(pgn), "-o", str(fetch.SERVER / fetch.file_name("2026-10"))], check=True)
    size = (fetch.SERVER / fetch.file_name("2026-10")).stat().st_size
    fetch.download("2026-10", size // 2, 1_000, say=lambda m: None, power=lambda say: None)
    q = ["--quota-games", "10000", "--bands", "1300,1500"]
    assert fetch.extract("2026-10", "t", q) == 3  # input ended first
    first = fetch.report("t")
    assert 0 < first["games_read"] < 4000
    fetch.download("2026-10", size, 1_000, say=lambda m: None, power=lambda say: None)
    assert fetch.extract("2026-10", "t", q) == 3  # all 4000 read, quotas not filled
    rep = fetch.report("t")
    assert rep["games_read"] == 4000
    assert rep["bands"]["1300"]["games"] + rep["bands"]["1500"]["games"] == 3200  # every 5th is bullet
    assert rep["reasons"]["not_blitz_or_rapid"] == 800
