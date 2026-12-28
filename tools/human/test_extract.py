"""human_extract end to end (DESIGN.md, Phase 5): quotas, resume after a cut
input and after a crash mid-shard (byte-identical to one uninterrupted run),
refusing changed settings. Synthetic Lichess-format games; no download.

Needs build/engine/human_extract (or PLY_BUILD_DIR); skipped without it.
"""
import os
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("PLY_BUILD_DIR", ROOT / "build" / "engine"))
EXE = next((BUILD / n for n in ("human_extract.exe", "human_extract") if (BUILD / n).exists()), None)
pytestmark = pytest.mark.skipif(EXE is None, reason="human_extract not built")

MOVES = ("1. e4 { [%clk 0:03:00] } 1... d5 { [%clk 0:03:00] } 2. e5 { [%clk 0:02:58] } 2... f5 { [%clk 0:02:59] } "
         "3. exf6 { [%clk 0:02:55] } 3... Nc6 { [%clk 0:02:57] } 4. fxg7 { [%clk 0:02:50] } 4... Nf6 { [%clk 0:02:50] } "
         "5. gxh8=Q { [%clk 0:02:45] } 5... Bg4 { [%clk 0:02:40] } 6. Nf3 { [%clk 0:02:30] } 6... Qd7 { [%clk 0:02:35] } "
         "7. Be2 { [%clk 0:02:31] } 7... O-O-O { [%clk 0:02:20] } 8. O-O { [%clk 0:00:09] } 8... e5 { [%clk 0:02:21] } "
         "1-0")
RECORD = 64
PER_GAME = 6  # 16 plies, the first 10 skipped


def game(i, white, black, event="Rated Blitz game", term="Normal"):
    return (f'[Event "{event}"]\n[Site "https://lichess.org/g{i:07d}"]\n[Result "1-0"]\n'
            f'[WhiteElo "{white}"]\n[BlackElo "{black}"]\n[TimeControl "180+2"]\n'
            f'[Termination "{term}"]\n\n{MOVES}\n\n')


def stream(n=60):
    """n games: bands 1300 and 1500 alternating, every 5th one rejected."""
    out = []
    for i in range(n):
        if i % 5 == 4:
            out.append(game(i, 1300, 1300, event="Rated Bullet game"))
        elif i % 2:
            out.append(game(i, 1490, 1510))
        else:
            out.append(game(i, 1310, 1280))
    return "".join(out).encode()


def run(out, data, *args):
    p = subprocess.run([str(EXE), "--out", str(out), "--bands", "1300,1500", "--shard-games", "4",
                        "--checkpoint-games", "1", *map(str, args)], input=data, capture_output=True)
    return p.returncode, p.stderr.decode()


def shards(out):
    return {p.relative_to(out).as_posix(): p.read_bytes() for p in sorted(Path(out).rglob("shard_*.bin"))}


def state(out):
    return (Path(out) / "state.txt").read_text()


def test_quota_stops_and_counts(tmp_path):
    code, err = run(tmp_path, stream(), "--quota-games", 10)
    assert code == 0, err
    s = shards(tmp_path)
    for band in ("b1300", "b1500"):
        files = [k for k in s if k.startswith(band)]
        assert sum(len(s[k]) for k in files) == 10 * PER_GAME * RECORD
        assert len(files) == 3  # 4 + 4 + 2 games, the third shard open
    assert "reason not_blitz_or_rapid " in state(tmp_path)


def test_input_ending_first_exits_3(tmp_path):
    code, err = run(tmp_path, stream(10), "--quota-games", 100)
    assert code == 3, err


def test_resume_after_a_cut_input_and_a_crash_is_byte_identical(tmp_path):
    data = stream()
    whole = tmp_path / "whole"
    assert run(whole, data, "--quota-games", 12)[0] == 0

    parts = tmp_path / "parts"
    cut = data[: len(data) * 2 // 5 + 37]  # mid-game: like a partial download
    code, err = run(parts, cut, "--quota-games", 12)
    assert code == 3, err
    # A crash after the last checkpoint: bytes written past the saved size.
    open_shards = sorted(parts.rglob("shard_*.bin"))
    with open(open_shards[-1], "ab") as f:
        f.write(b"\x99" * 100)
    code, err = run(parts, data, "--quota-games", 12)
    assert code == 0, err
    assert "resuming at byte" in err
    assert shards(parts) == shards(whole)
    assert state(parts) == state(whole)


def test_refuses_other_settings(tmp_path):
    assert run(tmp_path, stream(10), "--quota-games", 100)[0] == 3
    code, err = run(tmp_path, stream(), "--quota-games", 50)
    assert code == 1 and "refusing" in err


def test_input_shorter_than_the_saved_offset(tmp_path):
    assert run(tmp_path, stream(20), "--quota-games", 100)[0] == 3
    code, err = run(tmp_path, stream(5), "--quota-games", 100)
    assert code == 3 and "before the saved offset" in err
