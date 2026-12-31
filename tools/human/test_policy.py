"""policy.py and train_policy.py on synthetic games run through human_extract
and human_prep (no download, CPU only): planes, the legal mask, the split by
game, and a one-epoch training run end to end."""
import json
import os
import subprocess
import sys
from pathlib import Path

import pytest
torch = pytest.importorskip("torch")  # CI has no PyTorch: skipped there, run locally

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_extract  # noqa: E402
import policy  # noqa: E402

PREP_EXE = next((test_extract.BUILD / n for n in ("human_prep.exe", "human_prep")
                 if (test_extract.BUILD / n).exists()), None)
pytestmark = pytest.mark.skipif(test_extract.EXE is None or PREP_EXE is None, reason="tools not built")


@pytest.fixture(scope="module")
def prepared(tmp_path_factory):
    root = tmp_path_factory.mktemp("data")
    ext = root / "human" / "syn"
    subprocess.run([str(test_extract.EXE), "--out", str(ext), "--bands", "1300,1500", "--quota-games", "1000",
                    "--skip-plies", "0"], input=test_extract.stream(200), capture_output=True)
    prep = root / "human" / "prep" / "syn"
    subprocess.run([str(PREP_EXE), "--in", str(ext), "--out", str(prep)], check=True, capture_output=True)
    return root, policy.load(prep)


def test_planes_and_mask(prepared):
    _, d = prepared
    assert len(d) == 160 * 16  # 160 blitz games kept, 16 plies each
    idx = torch.arange(len(d))
    x = policy.planes(d, idx, clock=False)
    assert x.shape == (len(d), policy.PLANES, 8, 8)
    pieces = x[:, :12].flatten(2)
    assert torch.all(pieces.sum(1) <= 1)  # one piece per square at most
    assert torch.equal(pieces.sum((1, 2)).long(), (d.prep[:, :64] > 0).sum(1).long())
    assert torch.all(x[:, 21:] == 0)  # no clock in run 1
    black = ((d.prep[:, 84] >> 2) & 1).bool()
    assert torch.all(x[black, 12] == 1) and torch.all(x[~black, 12] == 0)
    assert torch.all(x[:, 19] == x[:, 19, :1, :1])  # a constant plane
    xc = policy.planes(d, idx, clock=True)
    assert torch.all(xc[:, 21] > 0) and torch.equal(xc[:, :21], x[:, :21])
    m = policy.legal_mask(d, idx)
    assert torch.equal((m == 0).sum(1), d.counts)
    t = d.u16(68)
    assert torch.all(m[idx, t] == 0)  # every played move is legal
    # The start position (ply 1 of each game): 20 legal moves, castling all.
    first = (d.u16(86) == 1)
    assert torch.all(d.counts[first] == 20) and torch.all(d.prep[first, 64] == 15)


def test_split_by_game(prepared):
    _, d = prepared
    v = policy.validation_mask(d)
    ids = policy.game_ids(d)
    for g in set(ids.tolist()):
        sel = torch.from_numpy(ids == g)
        assert v[sel].all() or not v[sel].any()  # a game is never split
    assert policy.validation_mask(d).equal(v)  # deterministic


def test_one_epoch_end_to_end(prepared, monkeypatch):
    root, d = prepared
    env = {**os.environ, "PLY_DATA": str(root)}
    script = Path(__file__).resolve().parent / "train_policy.py"
    r = subprocess.run([sys.executable, str(script), "--data", "syn", "--name", "t", "--filter30", "--cpu",
                        "--epochs", "2", "--blocks", "1", "--filters", "8", "--batch", "256"],
                       env=env, capture_output=True, text=True)
    # Every synthetic game has the same moves, so validation top-1 goes
    # past 65% at once: the leakage alarm must stop the run (exit 2).
    assert r.returncode == 2, r.stderr
    out = root / "human" / "runs" / "t"
    assert (out / "ALARM.txt").exists()
    lines = [json.loads(x) for x in (out / "epochs.jsonl").read_text().splitlines()]
    assert len(lines) == 1 and lines[0]["val"]["top1"] > 0.65
    v = lines[0]["val"]
    assert 0 <= v["top1"] <= v["top3"] <= v["top5"] <= 1 and v["n"] > 0
    assert json.loads((out / "result.json").read_text())["exit"] == 2
    s = json.loads((out / "settings.json").read_text())
    assert s["train"] + s["val"] + s["train_dropped_by_filter"] == len(d)
    # A second run with the same name is refused.
    again = subprocess.run([sys.executable, str(script), "--data", "syn", "--name", "t", "--cpu"], env=env,
                           capture_output=True, text=True)
    assert again.returncode != 0


def test_conv_head_map(prepared):
    _, d = prepared
    m = policy.conv_policy_map()
    dummy = policy.MOVE_PLANES * 64
    real = m[m != dummy]
    assert len(real) == len(torch.unique(real)) == 1792 + 72  # one plane entry per possible move
    assert int(m[d.legal.long()].max()) < dummy  # every legal move in the data has its own entry
    assert int(m[12 * 64 + 28]) == 0 * 7 * 64 + 1 * 64 + 12  # e2e4: north, distance 2, from e2
    assert int(m[6 * 64 + 21]) == (56 + policy.KNIGHT.index((-1, 2))) * 64 + 6  # g1f3
    net = policy.Net(1, 8, "conv")
    y = net(policy.planes(d, torch.arange(4), clock=False))
    assert y.shape == (4, policy.POLICY)
    assert torch.all(y[:, (m == dummy).nonzero().squeeze(1)] == 0)  # the never-legal classes
    assert sum(p.numel() for p in policy.Net(6, 64, "conv").parameters()) == 500_169
    assert sum(p.numel() for p in policy.Net(6, 64, "fc").parameters()) == 9_000_776


def test_film_starts_as_the_plain_net_and_reads_the_rating_planes(prepared):
    _, d = prepared
    torch.manual_seed(0)
    plain = policy.Net(2, 8, "conv")
    torch.manual_seed(0)
    film = policy.Net(2, 8, "conv", film=True)
    film.load_state_dict({**film.state_dict(), **plain.state_dict()})
    plain.eval(); film.eval()
    x = policy.planes(d, torch.arange(8), clock=False)
    assert torch.allclose(plain(x), film(x))  # zero-initialised: identical at the start
    extra = sum(p.numel() for p in film.parameters()) - sum(p.numel() for p in plain.parameters())
    assert extra == (2 * 32 + 32) + (32 * 2 * 2 * 8 + 2 * 2 * 8)
    with torch.no_grad():
        film.film[2].bias.normal_()
        film.film[2].weight.normal_()
    x2 = x.clone()
    x2[:, 19:21] = 1.0
    assert not torch.allclose(film(x), film(x2))  # the rating planes now reach every block
    print(sum(p.numel() for p in policy.Net(6, 64, "conv", film=True).parameters()))


def test_chunks_hold_exactly_the_split(prepared, tmp_path):
    import chunks
    root, d = prepared
    info = chunks.build(root / "human" / "prep" / "syn", tmp_path / "c", chunk=700, seed=3)
    val = policy.validation_mask(d)
    rows = lambda data: sorted(bytes(r) for r in data.prep.numpy())  # noqa: E731
    v = chunks.load_part(tmp_path / "c" / "val.prep", "cpu")
    assert info["val"] == int(val.sum()) == len(v) and info["positions"] == len(d)
    assert rows(v) == sorted(bytes(r) for r in d.prep[val].numpy())
    parts = [chunks.load_part(p, "cpu") for p in sorted((tmp_path / "c").glob("chunk_*.prep"))]
    assert [len(p) for p in parts] == info["chunks"] and all(len(p) <= 700 for p in parts)
    assert sorted(r for p in parts for r in rows(p)) == sorted(bytes(r) for r in d.prep[~val].numpy())
    # Each record's legal moves came along with it: same mask as in the source.
    src = {bytes(r): i for i, r in enumerate(d.prep.numpy())}
    for p in parts[:2] + [v]:
        k = torch.arange(len(p))
        back = torch.tensor([src[bytes(r)] for r in p.prep.numpy()])
        assert torch.equal(policy.legal_mask(p, k), policy.legal_mask(d, back))
    # Shuffled: the first chunk isn't simply the first records.
    assert rows(parts[0]) != sorted(bytes(r) for r in d.prep[~val][:len(parts[0])].numpy())
    # The same seed gives the same chunks.
    chunks.build(root / "human" / "prep" / "syn", tmp_path / "c2", chunk=700, seed=3)
    assert (tmp_path / "c" / "chunk_000.prep").read_bytes() == (tmp_path / "c2" / "chunk_000.prep").read_bytes()


def test_training_from_chunks(prepared, tmp_path):
    import chunks
    root, d = prepared
    chunks.build(root / "human" / "prep" / "syn", root / "human" / "chunks" / "syn", chunk=900, seed=1)
    env = {**os.environ, "PLY_DATA": str(root)}
    script = Path(__file__).resolve().parent / "train_policy.py"
    r = subprocess.run([sys.executable, str(script), "--chunks", "syn", "--name", "tc", "--filter30", "--cpu",
                        "--epochs", "1", "--blocks", "1", "--filters", "8", "--batch", "256", "--head", "conv"],
                       env=env, capture_output=True, text=True)
    assert r.returncode in (0, 2), r.stderr  # 2: the alarm (repetitive games)
    out = root / "human" / "runs" / "tc"
    rec = json.loads((out / "epochs.jsonl").read_text().splitlines()[0])
    val = policy.validation_mask(d)
    assert rec["trained_positions"] == int((~val & (d.u16(74) >= 30)).sum())
    assert rec["val"]["n"] == int(val.sum())


def test_pause_stop_resume_matches_an_uninterrupted_run(prepared):
    """A run paused after an epoch, then stopped at once (STOP), then resumed
    to the end gives the same epochs, stopping-rule state and weights as one
    run straight through (CPU: exactly)."""
    import time
    import chunks
    root, _ = prepared
    chunks.build(root / "human" / "prep" / "syn", root / "human" / "chunks" / "syn_r", chunk=700, seed=1)
    env = {**os.environ, "PLY_DATA": str(root)}
    script = Path(__file__).resolve().parent / "train_policy.py"
    runs = root / "human" / "runs"
    args = ["--chunks", "syn_r", "--filter30", "--cpu", "--epochs", "5", "--patience", "3", "--blocks", "1",
            "--filters", "8", "--batch", "64", "--head", "conv", "--film", "--lr", "0.01", "--alarm-top1", "1.01"]
    a = subprocess.run([sys.executable, str(script), *args, "--name", "ra"], env=env, capture_output=True, text=True)
    assert a.returncode == 0, a.stderr

    b = subprocess.Popen([sys.executable, str(script), *args, "--name", "rb"], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    while not (runs / "rb" / "status.json").exists() and b.poll() is None:
        time.sleep(0.05)
    (runs / "rb" / "PAUSE").write_text("")
    _, err = b.communicate()
    assert b.returncode == 4, err  # paused after an epoch
    done = len((runs / "rb" / "epochs.jsonl").read_text().splitlines())
    assert 1 <= done < 5 and not (runs / "rb" / "result.json").exists()
    assert json.loads((runs / "rb" / "status.json").read_text())["state"] == "paused"
    assert not (runs / "rb" / "PAUSE").exists()  # the request is used up

    # STOP: the resumed leg stops at the end of its first chunk (exit 5),
    # with a checkpoint there; the next leg starts at the second chunk.
    (runs / "rb" / "STOP").write_text("")
    r = subprocess.run([sys.executable, str(script), "--resume", "rb"], env=env, capture_output=True, text=True)
    assert r.returncode == 5, r.stderr
    assert len((runs / "rb" / "epochs.jsonl").read_text().splitlines()) == done
    assert json.loads((runs / "rb" / "status.json").read_text())["state"] == "stopped"
    st = torch.load(runs / "rb" / "state.pt", weights_only=False)
    assert st["epoch"] == done and st["partial"]["epoch"] == done + 1 and st["partial"]["chunks_done"] == 1
    assert not (runs / "rb" / "STOP").exists()
    r = subprocess.run([sys.executable, str(script), "--resume", "rb"], env=env, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    ea = [json.loads(x) for x in (runs / "ra" / "epochs.jsonl").read_text().splitlines()]
    eb = [json.loads(x) for x in (runs / "rb" / "epochs.jsonl").read_text().splitlines()]
    assert [e["epoch"] for e in eb] == [e["epoch"] for e in ea]
    for x, y in zip(ea, eb):
        assert x["train_loss"] == y["train_loss"] and x["val"]["loss"] == y["val"]["loss"] and x["lr"] == y["lr"]
    sa, sb = (torch.load(runs / n / "state.pt", weights_only=False) for n in ("ra", "rb"))
    assert sa["best"] == sb["best"] and sa["bad"] == sb["bad"] and sa["epoch"] == sb["epoch"]
    assert all(torch.equal(sa["model"][k], sb["model"][k]) for k in sa["model"])
    assert torch.equal(sa["gen"], sb["gen"])
    assert json.loads((runs / "rb" / "result.json").read_text())["best_epoch"] == \
        json.loads((runs / "ra" / "result.json").read_text())["best_epoch"]
    # A finished run can't be resumed.
    again = subprocess.run([sys.executable, str(script), "--resume", "rb"], env=env, capture_output=True, text=True)
    assert again.returncode != 0 and "already finished" in again.stderr


def test_state_from_weights_rebuilds_the_checkpoint_but_adam(prepared):
    """For full run 1 (no state.pt): the generator, RNG, best, counter and
    learning rate rebuilt from epochs.jsonl and epoch_NN.pt equal what a
    full checkpoint holds; only Adam's moments are fresh."""
    import shutil
    import chunks
    root, _ = prepared
    if not (root / "human" / "chunks" / "syn_s").exists():
        chunks.build(root / "human" / "prep" / "syn", root / "human" / "chunks" / "syn_s", chunk=700, seed=1)
    env = {**os.environ, "PLY_DATA": str(root)}
    here = Path(__file__).resolve().parent
    runs = root / "human" / "runs"
    r = subprocess.run([sys.executable, str(here / "train_policy.py"), "--chunks", "syn_s", "--filter30", "--cpu",
                        "--epochs", "3", "--patience", "3", "--blocks", "1", "--filters", "8", "--batch", "64",
                        "--head", "conv", "--lr", "0.05", "--alarm-top1", "1.01", "--name", "rs"],
                       env=env, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    shutil.copytree(runs / "rs", runs / "rt")
    (runs / "rt" / "state.pt").unlink()
    r = subprocess.run([sys.executable, str(here / "state_from_weights.py"), "rt", "3"], env=env,
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    real, made = (torch.load(runs / n / "state.pt", weights_only=False) for n in ("rs", "rt"))
    assert torch.equal(real["gen"], made["gen"]) and torch.equal(real["rng"], made["rng"])
    assert real["best"] == made["best"] and real["bad"] == made["bad"] and made["epoch"] == 3
    assert real["opt"]["param_groups"][0]["lr"] == made["opt"]["param_groups"][0]["lr"]
    assert all(torch.equal(real["model"][k], made["model"][k]) for k in real["model"])
    assert made["opt"]["state"] == {} and "rebuilt" in made
    again = subprocess.run([sys.executable, str(here / "state_from_weights.py"), "rt", "3"], env=env,
                           capture_output=True, text=True)
    assert again.returncode != 0  # never overwrites a state.pt


def test_min_delta_rule_on_full_run_1s_history():
    """The rule on full run 1's logged validation losses and learning rates:
    counted from epoch 1 it would have stopped after epoch 14; counted only
    after the second lr cut (after epoch 22) it hasn't stopped by epoch 23."""
    import train_policy
    loss = [1.628244, 1.596523, 1.577492, 1.567565, 1.560348, 1.555205, 1.550626, 1.548487, 1.546045,
            1.544037, 1.541138, 1.538414, 1.538042, 1.536722, 1.535300, 1.535198, 1.533031, 1.533140,
            1.521898, 1.521357, 1.521342, 1.521431, 1.518389]
    lr = [1e-3] * 18 + [3e-4] * 4 + [9e-5]
    recs = [{"epoch": i + 1, "lr": r, "val": {"loss": v}} for i, (v, r) in enumerate(zip(loss, lr))]
    stop = train_policy.min_delta_stop
    first = next(n for n in range(2, 24) if stop(recs[:n], 0.002, 0))
    assert first == 14
    assert not any(stop(recs[:n], 0.002, 2) for n in range(1, 24))
    more = lambda *v: recs + [{"epoch": 24 + i, "lr": 9e-5, "val": {"loss": x}} for i, x in enumerate(v)]
    assert not stop(more(1.5170), 0.002, 2)  # one small step: not yet
    assert stop(more(1.5170, 1.5165), 0.002, 2)  # two in a row
    assert not stop(more(1.5170, 1.5140), 0.002, 2)  # the second one big enough: the count restarts
    assert not stop(recs, 0.0, 0)  # 0: off


def test_min_delta_rule_ends_a_run_and_can_be_added_on_resume(prepared):
    """--min-delta from the start ends a run with result.json; added on
    --resume it's recorded in settings.json, and if the logged epochs
    already meet it the run finishes without training another epoch."""
    import chunks
    root, _ = prepared
    if not (root / "human" / "chunks" / "syn_m").exists():
        chunks.build(root / "human" / "prep" / "syn", root / "human" / "chunks" / "syn_m", chunk=700, seed=1)
    env = {**os.environ, "PLY_DATA": str(root)}
    script = Path(__file__).resolve().parent / "train_policy.py"
    runs = root / "human" / "runs"
    args = ["--chunks", "syn_m", "--filter30", "--cpu", "--epochs", "8", "--patience", "8", "--blocks", "1",
            "--filters", "8", "--batch", "64", "--head", "conv", "--lr", "0.01", "--alarm-top1", "1.01"]
    # A huge delta, counted from the start: epochs 2 and 3 both improve by less, so it ends after 3.
    r = subprocess.run([sys.executable, str(script), *args, "--name", "ma", "--min-delta", "10",
                        "--min-delta-after-cuts", "0"], env=env, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    assert len((runs / "ma" / "epochs.jsonl").read_text().splitlines()) == 3
    assert torch.load(runs / "ma" / "state.pt", weights_only=False)["finished"] == "min-improvement rule"
    assert (runs / "ma" / "result.json").exists()
    # Without the rule, three epochs one at a time (PAUSE after each) ...
    import time
    b = subprocess.Popen([sys.executable, str(script), *args, "--name", "mb"], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    while not (runs / "mb" / "status.json").exists() and b.poll() is None:
        time.sleep(0.05)
    (runs / "mb" / "PAUSE").write_text("")
    _, err = b.communicate()
    assert b.returncode == 4, err
    done = lambda: len((runs / "mb" / "epochs.jsonl").read_text().splitlines())
    while done() < 3:
        (runs / "mb" / "PAUSE").write_text("")
        r = subprocess.run([sys.executable, str(script), "--resume", "mb"], env=env, capture_output=True, text=True)
        assert r.returncode == 4, r.stderr
    n = done()
    # ... as a run from before the rule (full run 1): no rule keys in its settings ...
    sp = runs / "mb" / "settings.json"
    old = {k: v for k, v in json.loads(sp.read_text()).items() if not k.startswith("min_delta")}
    sp.write_text(json.dumps(old, indent=1))
    # ... then the rule added on resume: met by the history, no fourth epoch.
    r = subprocess.run([sys.executable, str(script), "--resume", "mb", "--min-delta", "10",
                        "--min-delta-after-cuts", "0"], env=env, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    s = json.loads((runs / "mb" / "settings.json").read_text())
    assert s["min_delta"] == 10 and s["min_delta_after_cuts"] == 0 and set(s["added_on_resume"]) == {
        "min_delta", "min_delta_after_cuts"}
    assert done() == n and "already met" in r.stdout
    assert torch.load(runs / "mb" / "state.pt", weights_only=False)["finished"] == "min-improvement rule"
