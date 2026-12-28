"""Export, dataset and the C++ inference against the numpy reference, with
random nets (no torch, no trained net: runs in CI).

Needs build/engine/datagen and nnue_eval (or PLY_BUILD_DIR); skipped
without them.
"""
import os
import subprocess
from pathlib import Path

import numpy as np
import pytest

import dataset
import export
import packed

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("PLY_BUILD_DIR", ROOT / "build" / "engine"))


def exe(name):
    for n in (name + ".exe", name):
        if (BUILD / n).exists():
            return BUILD / n
    return None


DATAGEN, NNUE_EVAL = exe("datagen"), exe("nnue_eval")
needs_build = pytest.mark.skipif(DATAGEN is None or NNUE_EVAL is None, reason="engine tools not built")


def random_float_net(seed, scale=1.98):
    r = np.random.default_rng(seed)
    return (r.uniform(-scale, scale, (export.INPUTS, export.HIDDEN)), r.uniform(-0.5, 1.5, export.HIDDEN),
            r.uniform(-scale, scale, 2 * export.HIDDEN), r.uniform(-1, 1))


def run(*args):
    return subprocess.run([str(a) for a in args], check=True, capture_output=True, text=True).stdout


@pytest.fixture(scope="module")
def shard(tmp_path_factory):
    out = tmp_path_factory.mktemp("shard") / "s.bin"
    run(DATAGEN, "gen", "--out", out, "--seed", 5, "--games", 4, "--nodes", 300)
    return out


@needs_build
@pytest.mark.parametrize("seed", [1, 2])
def test_cpp_equals_reference_exactly(tmp_path, shard, seed):
    q = export.quantize(*random_float_net(seed))
    net = tmp_path / "net.nnue"
    net.write_bytes(export.to_bytes(q))
    recs = np.asarray(packed.read(shard))
    stm, nstm = dataset.features(recs)
    want = export.reference_raw(q, stm, nstm)
    lines = run(NNUE_EVAL, net, shard).split()
    got_raw = np.array(lines[0::2], np.int64)
    got_cp = np.array(lines[1::2], np.int64)
    assert len(got_raw) == len(recs) > 100
    assert np.array_equal(got_raw, want)
    assert np.array_equal(got_cp, export.to_centipawns(want))
    # The random net really uses both sides of the clamp.
    assert (want != want[0]).any()


def test_file_round_trip():
    q = export.quantize(*random_float_net(3))
    data = export.to_bytes(q)
    sizes = {(128, 1): 197_412, (256, 1): 394_788, (512, 1): 789_540, (256, 4): 1_574_436}
    assert len(data) == export.FILE_BYTES == sizes.get((export.HIDDEN, export.BUCKETS), len(data))
    assert data[8:12] == (1 if export.BUCKETS == 1 else 2).to_bytes(4, "little")  # the version
    back = export.read(data)
    assert np.array_equal(back.w1, q.w1) and np.array_equal(back.b1, q.b1)
    assert np.array_equal(back.w2, q.w2) and back.b2 == q.b2
    assert len(export.sha8(data)) == 8


def test_refuses_overflow():
    w1, b1, w2, b2 = random_float_net(4)
    with pytest.raises(ValueError, match="accumulator"):
        export.quantize(np.full_like(w1, 4.0), b1, w2, b2)
    with pytest.raises(ValueError, match="W1 doesn't fit"):
        export.quantize(np.full_like(w1, 129.0), b1, w2, b2)      # 129 x 255 > 32767
    with pytest.raises(ValueError, match="b1 doesn't fit"):
        export.quantize(w1, np.full_like(b1, -129.0), w2, b2)
    with pytest.raises(ValueError, match="w2 doesn't fit"):
        export.quantize(w1, b1, np.full_like(w2, 128.5), b2)      # 128.5 x 256 > 32767
    with pytest.raises(ValueError, match="b2 doesn't fit"):
        export.quantize(w1, b1, w2, 40000.0)                      # x 65,280 > 2^31
    if 2 * export.HIDDEN * export.QA * 32767 > 2**31 - 1:  # 256 and up; at 128 int16 w2 can't overflow it
        with pytest.raises(ValueError, match="output"):
            export.quantize(w1, b1, np.full_like(w2, 127.0), b2)  # fits int16, sum doesn't fit int32
    with pytest.raises(ValueError, match="NaN"):
        export.quantize(w1, b1, np.where(np.arange(2 * export.HIDDEN) == 7, np.nan, w2), b2)


def test_largest_safe_w2_is_accepted_and_margins_reported():
    w1, b1, w2, b2 = random_float_net(6)
    # The largest uniform |w2| the output check allows: QA * 2 * HIDDEN * q <= 2^31 - 1.
    q_max = (2**31 - 1 - abs(round(b2 * export.QA * export.QB))) // (export.QA * 2 * export.HIDDEN)
    int32_bound = q_max <= 32767  # at 128 the int16 limit comes first
    q = export.quantize(w1, b1, np.full_like(w2, min(q_max, 32767) / export.QB), b2)
    assert q.margins["output"]["headroom"] >= 1.0
    assert set(q.margins) == {"W1", "b1", "w2", "b2", "accumulator", "output"}
    assert "headroom" in export.format_margins(q.margins)
    with pytest.raises(ValueError, match="output" if int32_bound else "w2 doesn't fit"):
        export.quantize(w1, b1, np.full_like(w2, (min(q_max, 32767) + 2) / export.QB), b2)


def test_centipawns_truncate_toward_zero():
    one = export.QA * export.QB  # raw value of 400 cp
    assert export.to_centipawns(np.array([one - 1, 1 - one, one, -one])).tolist() == [399, -399, 400, -400]


def records_from_fens(tmp_path, fens):
    src, out = tmp_path / "f.txt", tmp_path / "f.bin"
    src.write_text("".join(f"{f} | 0 | d\n" for f in fens))
    run(DATAGEN, "encode", src, out)
    return np.asarray(packed.read(out))


@needs_build
def test_dedup_ignores_impossible_en_passant(tmp_path):
    recs = records_from_fens(tmp_path, [
        # After e2-e4 with no black pawn on d4/f4: e3 can't be taken.
        "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1",
        "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1",
        # A black pawn on d4 can take on e3: a different position.
        "rnbqkbnr/ppp1pppp/8/8/3pP3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 3",
        "rnbqkbnr/ppp1pppp/8/8/3pP3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 3",
        # White to move: a white pawn on e5 can take d6 (d7-d5 just played).
        "rnbqkbnr/ppp1pppp/8/3pP3/8/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 3",
        "rnbqkbnr/ppp1pppp/8/3pP3/8/8/PPPP1PPP/RNBQKBNR w KQkq - 0 3",
        # The same, but no white pawn beside d5 (an h-file edge case too).
        "rnbqkbnr/ppppppp1/8/7p/8/8/PPPPPPPP/RNBQKBNR w KQkq h6 0 2",
        "rnbqkbnr/ppppppp1/8/7p/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 2",
    ])
    k = dataset.dedup_keys(recs)
    assert k[0] == k[1]
    assert k[2] != k[3]
    assert k[4] != k[5]
    assert k[6] == k[7]
    # Move counters never count: same position, other clocks.
    more = records_from_fens(tmp_path, ["8/8/4k3/8/8/4K3/8/8 w - - 0 1", "8/8/4k3/8/8/4K3/8/8 w - - 12 40"])
    k2 = dataset.dedup_keys(more)
    assert k2[0] == k2[1]


@needs_build
def test_features_of_the_start_position(tmp_path):
    recs = records_from_fens(tmp_path, ["rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
                                        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR b KQkq - 0 1"])
    stm, nstm = dataset.features(recs)
    # Symmetric position: each side sees the same set of features.
    assert sorted(stm[0]) == sorted(nstm[0]) == sorted(stm[1])
    assert 0 * 64 + 12 in stm[0]          # our pawn on e2
    assert 11 * 64 + 60 in stm[0]         # their king on e8
    assert (stm[0] != dataset.PAD).sum() == 32


@needs_build
def test_split_by_shard_and_dedup_across(tmp_path):
    d = tmp_path / "run"
    d.mkdir()
    for i in range(4):
        out = d / f"shard_{i:05d}.bin"
        # Shard 3 repeats shard 0's games: every validation position is
        # also in training and must go.
        run(DATAGEN, "gen", "--out", out, "--seed", 100 + (0 if i == 3 else i), "--games", 2, "--nodes", 200)
    tr, va, info = dataset.load_run(str(d), val_every=20)
    assert info["val_shards"] == ["shard_00003.bin"]
    assert len(va.records) == 0 and info["val_records"] > 0
    tr_keys = set(dataset.dedup_keys(tr.records).tolist())
    assert len(tr_keys) == len(tr.records)  # no duplicates left in training


@needs_build
def test_cached_load_equals_a_fresh_one(tmp_path):
    d = tmp_path / "run"
    d.mkdir()
    for i in range(3):
        run(DATAGEN, "gen", "--out", d / f"shard_{i:05d}.bin", "--seed", 300 + i, "--games", 2, "--nodes", 200)
    fresh = dataset.load_run(str(d), val_every=20)
    first = dataset.load_run_cached(str(d), str(tmp_path / "cache"), val_every=20)
    again = dataset.load_run_cached(str(d), str(tmp_path / "cache"), val_every=20)  # from the file
    assert len(list((tmp_path / "cache").glob("*.npz"))) == 1
    for got in (first, again):
        assert got[2] == fresh[2]
        for a, b in zip(got[:2], fresh[:2]):
            assert np.array_equal(np.asarray(a.records).view(np.uint8), np.asarray(b.records).view(np.uint8))
            for f in ("stm", "nstm", "score", "result"):
                assert np.array_equal(getattr(a, f), getattr(b, f))


@needs_build
def test_pooled_runs_split_each_run_and_dedup_across_runs(tmp_path):
    runs = []
    for r, seeds in (("a", (400, 401, 402)), ("b", (500, 400, 501))):
        d = tmp_path / r
        d.mkdir()
        for i, seed in enumerate(seeds):
            # b's shard 1 (training) repeats a's shard 0 (training): pooled,
            # those positions are kept once. b's last shard is validation.
            run(DATAGEN, "gen", "--out", d / f"shard_{i:05d}.bin", "--seed", seed, "--games", 2, "--nodes", 200)
        runs.append(str(d))
    # Pooled validation = each run's own validation shard (its last, here),
    # never a training shard of either run.
    tr, va, info = dataset.load_run(runs, val_every=20)
    assert info["val_shards"] == ["a/shard_00002.bin", "b/shard_00002.bin"]
    assert info["train_shards"] == ["a/shard_00000.bin", "a/shard_00001.bin",
                                    "b/shard_00000.bin", "b/shard_00001.bin"]
    tr_keys = dataset.dedup_keys(tr.records)
    assert len(set(tr_keys.tolist())) == len(tr_keys)  # the repeated shard kept once
    assert not np.isin(dataset.dedup_keys(va.records), tr_keys).any()
    singles = [dataset.load_run(d, val_every=20)[2] for d in runs]
    assert info["train_records"] == sum(s["train_records"] for s in singles)
    assert info["train_kept"] < sum(s["train_kept"] for s in singles)

    # A validation position of one run that is in the other run's training
    # is dropped too.
    c = tmp_path / "c"
    c.mkdir()
    for i, seed in enumerate((600, 400)):  # c's validation shard = a's shard 0
        run(DATAGEN, "gen", "--out", c / f"shard_{i:05d}.bin", "--seed", seed, "--games", 2, "--nodes", 200)
    _, va_c, info_c = dataset.load_run([runs[0], str(c)], val_every=20)
    assert info_c["val_shards"] == ["a/shard_00002.bin", "c/shard_00001.bin"]
    a0 = dataset.dedup_keys(np.asarray(packed.read(tmp_path / "a" / "shard_00000.bin")))
    assert info_c["val_records"] > info_c["val_kept"]
    assert not np.isin(dataset.dedup_keys(va_c.records), a0).any()  # c's validation all gone

    # The cache: one file per pooled set, named after both runs.
    cache = tmp_path / "cache"
    got = dataset.load_run_cached(runs, str(cache), val_every=20)
    again = dataset.load_run_cached(runs, str(cache), val_every=20)
    assert [p.name for p in cache.glob("*.npz")] == ["a+b-3+3shards-val20.npz"]
    assert got[2] == again[2] == info
    assert dataset.run_dirs("X", "a+b") == [os.path.join("X", "a"), os.path.join("X", "b")]


@needs_build
def test_game_ids_find_every_game(tmp_path):
    files = []
    for i, games in enumerate((7, 5)):
        out = tmp_path / f"g{i}.bin"
        run(DATAGEN, "gen", "--out", out, "--seed", 700 + i, "--games", games, "--nodes", 200)
        files.append(out)
    recs = np.concatenate([np.asarray(packed.read(f)) for f in files])
    ids = dataset.game_ids(recs)
    assert ids.max() + 1 == 12
    assert (np.diff(ids) >= 0).all()
    # Removing positions (duplicates) never splits a game.
    keep = np.sort(np.random.default_rng(1).choice(len(recs), len(recs) // 2, replace=False))
    assert dataset.game_ids(recs[keep]).max() + 1 <= 12


def test_bucketize():
    """The cached 768-space indices -> this pipeline's inputs. With 1 bucket
    only the padding changes (768 = INPUTS, the same row). With 4, each row
    moves into its own king's bucket (engine/src/nnue.h, kingBucket)."""
    assert export.PAD == dataset.PAD
    king = export.OWN_KING
    # Rows: own king on e1 (bucket 1), c1 (0), e2 (2), e5 (3); a pawn on a2
    # (feature 8) and their king on e8 (11 * 64 + 60) in each, then padding.
    rows = np.full((4, 32), dataset.PAD, np.int16)
    for i, ksq in enumerate([4, 2, 12, 36]):
        rows[i, :3] = [8, king + ksq, 11 * 64 + 60]
    got = export.bucketize(rows)
    assert (got[:, 3:] == export.INPUTS).all()
    if export.BUCKETS == 1:
        assert (got[:, :3] == rows[:, :3]).all()
    else:
        for i, bucket in enumerate([1, 0, 2, 3]):
            assert list(got[i, :3]) == [b + bucket * 768 for b in rows[i, :3]]
    # The table is kingBucket's: rank 1 a-d, rank 1 e-h, ranks 2-3, 4-8.
    assert list(export.BUCKET_OF[:8]) == [0, 0, 0, 0, 1, 1, 1, 1]
    assert set(export.BUCKET_OF[8:24]) == {2} and set(export.BUCKET_OF[24:]) == {3}
