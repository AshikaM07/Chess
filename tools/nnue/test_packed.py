"""The Python reader against the C++ writer, on the same files: a round trip
and the sign test (DESIGN.md, Phase 4, "Training data").

    python -m pytest tools/nnue

Needs the built datagen binary (build/engine/datagen[.exe], or the path in
PLY_DATAGEN); skipped when it is missing.
"""
import os
import random
import subprocess
from pathlib import Path

import numpy as np
import pytest

import packed as fmt

ROOT = Path(__file__).resolve().parents[2]


def find_datagen():
    env = os.environ.get("PLY_DATAGEN")
    if env:
        return Path(env)
    for name in ("datagen.exe", "datagen"):
        p = ROOT / "build" / "engine" / name
        if p.exists():
            return p
    return None


DATAGEN = find_datagen()
needs_datagen = pytest.mark.skipif(DATAGEN is None or not DATAGEN.exists(),
                                   reason="datagen not built")

FENS = [
    ("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 25, "d"),
    ("rnbqkbnr/ppp1pppp/8/8/3pP3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 3", -40, "b"),
    ("rnbqkbnr/pppp1ppp/8/3Pp3/8/8/PPP1PPPP/RNBQKBNR w KQkq e6 0 3", 120, "w"),
    ("r3k2r/8/8/8/8/8/8/R3K2R w Kq - 37 112", 32767, "w"),
    ("r3k2r/8/8/8/8/8/8/R3K2R b Qk - 0 9999", -32767, "b"),
    ("8/8/4k3/8/8/4K3/8/8 b - - 99 60", 0, "d"),
    ("2kr3r/ppp2ppp/2n5/3qp3/1b1P2b1/2N1BN2/PPP1QPPP/R3K2R w KQ - 4 11", -315, "b"),
]
RESULT_CODE = {"w": fmt.WHITE_WIN, "d": fmt.DRAW, "b": fmt.BLACK_WIN}


def run(*args):
    return subprocess.run([str(DATAGEN), *map(str, args)], check=True,
                          capture_output=True, text=True).stdout


@needs_datagen
def test_cpp_records_read_in_python(tmp_path):
    src, out = tmp_path / "in.txt", tmp_path / "out.bin"
    src.write_text("".join(f"{f} | {s} | {r}\n" for f, s, r in FENS))
    run("encode", src, out)
    recs = fmt.read(out)
    assert len(recs) == len(FENS)
    for rec, (fen, score, result) in zip(recs, FENS):
        assert fmt.to_fen(rec) == fen
        assert int(rec["score"]) == score
        assert int(rec["result"]) == RESULT_CODE[result]


@needs_datagen
def test_python_and_cpp_decode_the_same_shard(tmp_path):
    """A real (tiny) self-play shard: every record decodes the same in both."""
    out = tmp_path / "shard.bin"
    run("gen", "--out", out, "--seed", 3, "--games", 1, "--nodes", 500)
    assert (tmp_path / "shard.bin.json").exists()
    assert not (tmp_path / "shard.bin.tmp").exists()
    recs = fmt.read(out)
    assert len(recs) > 0
    lines = run("decode", out).splitlines()
    assert len(lines) == len(recs)
    names = {fmt.WHITE_WIN: "w", fmt.DRAW: "d", fmt.BLACK_WIN: "b"}
    for rec, line in zip(recs, lines):
        assert f"{fmt.to_fen(rec)} | {int(rec['score'])} | {names[int(rec['result'])]}" == line


@needs_datagen
def test_gen_is_deterministic(tmp_path):
    a, b = tmp_path / "a.bin", tmp_path / "b.bin"
    for p in (a, b):
        run("gen", "--out", p, "--seed", 9, "--games", 1, "--nodes", 300)
    assert a.read_bytes() == b.read_bytes()


# The sign test: a queen up, each side, each side to move. The stored score
# and result follow White; after to_side_to_move they follow the mover.
SIGN_CASES = [
    ("4k3/8/8/8/8/8/3Q4/4K3 w - - 0 1", +1),
    ("4k3/8/8/8/8/8/3Q4/4K3 b - - 0 1", +1),
    ("4k3/3q4/8/8/8/8/8/4K3 w - - 0 1", -1),
    ("4k3/3q4/8/8/8/8/8/4K3 b - - 0 1", -1),
]


@needs_datagen
@pytest.mark.parametrize("fen,white_sign", SIGN_CASES)
def test_sign(tmp_path, fen, white_sign):
    out = tmp_path / "one.bin"
    run("label", fen, 5000, "w" if white_sign > 0 else "b", out)
    rec = fmt.read(out)
    assert int(rec["score"][0]) * white_sign > 500
    assert int(rec["result"][0]) == (fmt.WHITE_WIN if white_sign > 0 else fmt.BLACK_WIN)
    stm_score, stm_result = fmt.to_side_to_move(rec)
    mover_sign = white_sign if " w " in fen else -white_sign
    assert int(stm_score[0]) * mover_sign > 500
    assert float(stm_result[0]) == (1.0 if mover_sign > 0 else 0.0)


def test_to_side_to_move_without_engine():
    recs = np.zeros(4, dtype=fmt.RECORD)
    recs["flags"] = [0, 1, 0, 1]          # w, b, w, b
    recs["score"] = [100, 100, -50, -50]
    recs["result"] = [2, 2, 1, 0]
    score, result = fmt.to_side_to_move(recs)
    assert score.tolist() == [100, -100, -50, 50]
    assert result.tolist() == [1.0, 0.0, 0.5, 1.0]


def test_fen_from_hand_built_record():
    rng = random.Random(1)
    rec = np.zeros(1, dtype=fmt.RECORD)[0]
    # White king e1 (4), black king e8 (60), a white knight on a random square.
    sq = rng.choice([s for s in range(64) if s not in (4, 60)])
    squares = sorted([(4, 5), (60, 11), (sq, 1)])
    rec["occ"] = sum(1 << s for s, _ in squares)
    codes = [p for _, p in squares]
    rec["pieces"][0] = codes[0] | codes[1] << 4
    rec["pieces"][1] = codes[2]
    rec["fullmove"] = 1
    fen = fmt.to_fen(rec)
    assert fen.endswith(" w - - 0 1")
    assert sorted(fmt.piece_squares(rec)) == squares


def test_rejects_partial_records(tmp_path):
    p = tmp_path / "bad.bin"
    p.write_bytes(b"\0" * 33)
    with pytest.raises(ValueError):
        fmt.read(p)


# Experiment 2 (DESIGN.md): --eval nnue searches with the embedded net. The
# default stays classic, with the shard's bytes and .json unchanged.
@needs_datagen
def test_gen_nnue_is_deterministic_and_not_classic(tmp_path):
    import json
    c, n1, n2 = tmp_path / "c.bin", tmp_path / "n1.bin", tmp_path / "n2.bin"
    run("gen", "--out", c, "--seed", 9, "--games", 1, "--nodes", 300)
    for p in (n1, n2):
        run("gen", "--out", p, "--seed", 9, "--games", 1, "--nodes", 300, "--eval", "nnue")
    assert n1.read_bytes() == n2.read_bytes()
    assert n1.read_bytes() != c.read_bytes()
    nj = json.loads((tmp_path / "n1.bin.json").read_text())
    assert nj["eval"] == "nnue" and nj["net"].startswith("ply-") and nj["net"].endswith(".nnue")
    cj = json.loads((tmp_path / "c.bin.json").read_text())
    assert "eval" not in cj and "net" not in cj
    explicit = tmp_path / "e.bin"
    run("gen", "--out", explicit, "--seed", 9, "--games", 1, "--nodes", 300, "--eval", "classic")
    assert explicit.read_bytes() == c.read_bytes()
    assert (tmp_path / "e.bin.json").read_text() == (tmp_path / "c.bin.json").read_text()
    recs = fmt.read(n1)
    assert len(recs) > 0 and all(abs(int(s)) <= 2000 for s in recs["score"])


@needs_datagen
def test_gen_refuses_an_unknown_eval(tmp_path):
    r = subprocess.run([str(DATAGEN), "gen", "--out", str(tmp_path / "x.bin"), "--seed", "1",
                        "--games", "1", "--eval", "hce"], capture_output=True, text=True)
    assert r.returncode == 2
    assert not (tmp_path / "x.bin").exists()
