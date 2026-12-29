"""fetch.py with a local file:// "server" (no network): ranged chunks equal
the file, a rerun continues without downloading again, --limit is never
passed, the extract pipe reads a partial .zst, and the battery pause."""
import hashlib
import importlib
import json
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


# ---- sample mode: frames from across the month (pzstd layout) ----

def pzstd_file(text: bytes, frame_bytes: int = 32 * 1024) -> tuple[bytes, list]:
    """Lichess's layout: independent zstd frames of frame_bytes of PGN each
    (cut mid-game), each after a skippable frame holding its size. Returns the
    file and [(offset, size)] of its frames."""
    out, frames = bytearray(), []
    for i in range(0, len(text), frame_bytes):
        z = subprocess.run([ZSTD, "-q", "-1", "-c"], input=text[i:i + frame_bytes], capture_output=True,
                           check=True).stdout
        out += bytes.fromhex("502a4d1804000000") + len(z).to_bytes(4, "little")
        frames.append((len(out), len(z)))
        out += z
    return bytes(out), frames


def games(first_id: int, n: int) -> bytes:
    return b"".join(test_extract.game(first_id + i, 1490, 1510).encode() for i in range(n))


needs_tools = pytest.mark.skipif(ZSTD is None or test_extract.EXE is None, reason="zstd or human_extract missing")
Q = ["--quota-games", "100000", "--bands", "1300,1500"]


@pytest.fixture
def month_file(fetch, monkeypatch):
    if ZSTD is None:
        pytest.skip("zstd missing")
    monkeypatch.setenv("PLY_ZSTD", ZSTD)
    if test_extract.EXE is not None:
        monkeypatch.setenv("PLY_HUMAN_EXTRACT", str(test_extract.EXE))
    text = games(0, 2000)
    data, frames = pzstd_file(text)
    (fetch.SERVER / fetch.file_name("2026-10")).write_bytes(data)
    return text, data, frames


def test_curl_is_ipv4_only(fetch):
    assert fetch.CURL[:2] == ["curl", "-4"]


def test_plan_is_fixed_by_seed_and_month(fetch):
    a = fetch.plan_sample("2026-10", 10_000_000, 40, 1, seed=1)
    assert a == fetch.plan_sample("2026-10", 10_000_000, 40, 1, seed=1)
    assert a["starts"] != fetch.plan_sample("2026-10", 10_000_000, 40, 1, seed=2)["starts"]
    assert a["starts"] != fetch.plan_sample("2026-11", 10_000_000, 40, 1, seed=1)["starts"]
    width = 10_000_000 // 40
    assert all(i * width <= s < (i + 1) * width for i, s in enumerate(a["starts"]))
    assert sorted(a["order"]) == list(range(40)) and a["order"] != list(range(40))


def test_whole_games_drops_both_cut_ends():
    text = games(0, 5)
    cut = text[100:-100]
    kept = __import__("fetch").whole_games(cut)
    assert kept.count(b"[Event ") == 3 and kept.startswith(b"[Event ") and kept in text
    assert __import__("fetch").whole_games(text).count(b"[Event ") == 4  # the last one always goes


def test_locate_finds_the_next_frames(fetch, month_file):
    _, data, frames = month_file
    url = f"{fetch.BASE_URL}/{fetch.file_name('2026-10')}"
    k = 7
    start = frames[k][0] - 5  # just inside the frame before: the next marked frame is k
    got = fetch.locate_frames(url, start, 2, chunk=97)  # tiny reads: markers split across reads
    assert [(o, len(b)) for o, b in got] == frames[k + 1:k + 3] or [(o, len(b)) for o, b in got] == frames[k:k + 2]
    for off, b in got:
        assert b == data[off:off + len(b)]
    # From the last frame's middle: nothing after it, nothing returned.
    assert fetch.locate_frames(url, frames[-1][0] + 1, 1) == []


@needs_tools
def test_sample_reads_planned_frames_resumes_and_refuses_other_plans(fetch, month_file):
    text, data, frames = month_file
    starts = {o for o, _ in frames}
    code = fetch.sample("2026-10", "s", 8, 2, 1, Q, say=lambda m: None, power=lambda say: None)
    assert code == 3  # quotas not filled: every planned frame read
    plan = json.loads((fetch.HUMAN / "s" / "sample.json").read_text())
    assert plan["seed"] == 1 and plan["slices"] == 8 and plan["frames_per_slice"] == 2
    read = []
    for s in map(str, range(8)):
        run = plan["runs"][s]
        assert run["complete"]
        for fr in run["frames"]:
            assert fr["offset"] in starts
            assert fr["sha256"] == hashlib.sha256(data[fr["offset"]:fr["offset"] + fr["size"]]).hexdigest()
            read.append(fr["offset"])
    # Every whole game of every distinct frame read once, in the plan's order.
    expect = sum(fetch.whole_games(subprocess.run([ZSTD, "-dcq"], input=data[o:o + n], capture_output=True,
                                                   check=True).stdout).count(b"[Event ")
                 for o, n in frames if o in set(read))
    assert fetch.report("s")["games_read"] == expect

    # The same sample interrupted after 3 slices, then resumed: identical
    # shards, and the frames already on disk aren't downloaded again.
    calls = {"n": 0}

    def power(say):
        calls["n"] += 1
        if calls["n"] == 4:
            raise KeyboardInterrupt

    with pytest.raises(KeyboardInterrupt):
        fetch.sample("2026-10", "r", 8, 2, 1, Q, say=lambda m: None, power=power)
    downloads = []
    real = fetch.locate_frames
    fetch.locate_frames = lambda *a, **k: downloads.append(a[1]) or real(*a, **k)
    try:
        assert fetch.sample("2026-10", "r", 8, 2, 1, Q, say=lambda m: None, power=lambda say: None) == 3
    finally:
        fetch.locate_frames = real
    assert len(downloads) == 5  # only the five slices not reached before
    assert test_extract.shards(fetch.HUMAN / "r") == test_extract.shards(fetch.HUMAN / "s")
    assert (fetch.HUMAN / "r" / "state.txt").read_text() == (fetch.HUMAN / "s" / "state.txt").read_text()

    with pytest.raises(SystemExit):
        fetch.sample("2026-10", "r", 8, 2, 2, Q, say=lambda m: None, power=lambda say: None)


@needs_tools
def test_sample_stops_at_the_quota(fetch, month_file):
    code = fetch.sample("2026-10", "q", 20, 1, 1, ["--quota-games", "30", "--bands", "1500"],
                        say=lambda m: None, power=lambda say: None)
    assert code == 0
    plan = json.loads((fetch.HUMAN / "q" / "sample.json").read_text())
    assert len(plan["runs"]) < 20  # stopped before downloading every slice


@needs_tools
def test_leakage_by_game_id(fetch, month_file, monkeypatch):
    fetch.sample("2026-10", "oct", 4, 1, 1, Q, say=lambda m: None, power=lambda say: None)
    fetch.sample("2026-10", "oct2", 4, 1, 1, Q, say=lambda m: None, power=lambda say: None)
    nov, _ = pzstd_file(games(500_000, 600))
    (fetch.SERVER / fetch.file_name("2026-11")).write_bytes(nov)
    fetch.sample("2026-11", "nov", 4, 1, 1, Q, say=lambda m: None, power=lambda say: None)
    clean = fetch.leakage("oct", "nov")
    assert clean["games_a"] > 0 and clean["games_b"] > 0 and clean["shared"] == 0
    assert fetch.leakage("oct", "oct2")["shared"] == fetch.leakage("oct", "oct2")["games_a"] > 0


def test_a_failed_stream_is_retried_then_raises(fetch, month_file):
    """curl failing mid-stream must not look like the end of the file (one
    slice of the full 2026-10 sample was recorded with 0 frames that way)."""
    _, data, frames = month_file
    url = f"{fetch.BASE_URL}/{fetch.file_name('2026-10')}"
    slept = []
    with pytest.raises(RuntimeError):
        fetch.locate_frames(url + ".missing", 0, 2, sleep=slept.append)  # curl fails every time
    assert slept == [10, 20, 30, 40]
    # A real end of the file is not a failure: nothing after the last frame.
    assert fetch.locate_frames(url, frames[-1][0] + 1, 1, sleep=slept.append) == []
    # And stopping curl ourselves after the frames isn't one either.
    got = fetch.locate_frames(url, 0, 2, sleep=slept.append)
    assert [(o, len(b)) for o, b in got] == frames[:2] and slept == [10, 20, 30, 40]
