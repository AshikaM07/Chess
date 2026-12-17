"""The rule for choosing lambda (DESIGN.md, "Choosing λ"), on made-up
per-position errors. sweep.py imports torch: skipped without it."""
import numpy as np
import pytest

pytest.importorskip("torch")

import sweep  # noqa: E402


def games(n_games=400, per_game=50):
    return np.repeat(np.arange(n_games), per_game)


def noisy(gids, mean, seed, game_sd=0.02, pos_sd=0.05):
    r = np.random.default_rng(seed)
    game_effect = r.normal(0, game_sd, gids.max() + 1)[gids]   # shared by both nets: paired
    return np.clip(mean + game_effect + r.normal(0, pos_sd, len(gids)), 0, None), game_effect


def test_a_clear_winner_is_chosen():
    g = games()
    base, shared = noisy(g, 0.10, 1)
    other = np.clip(0.13 + shared + np.random.default_rng(2).normal(0, 0.05, len(g)), 0, None)
    d = sweep.choose(["l0", "l0.25"], [0.0, 0.25], [base, other], g)
    assert d["chosen"] == "l0" and not d["within_noise"]
    assert d["bootstrap_95"][0] > 0


def test_within_noise_prefers_lambda_near_quarter():
    g = games()
    a, shared = noisy(g, 0.100, 3)
    b = np.clip(0.1001 + shared + np.random.default_rng(4).normal(0, 0.05, len(g)), 0, None)
    c = a + 0.05  # clearly worse
    d = sweep.choose(["l0", "l0.25", "l0.5"], [0.0, 0.25, 0.5], [a, b, c], g)
    assert d["within_noise"]
    assert d["chosen"] == "l0.25"
    assert d["ranking_by_result_loss"][-1] == "l0.5"


def test_equally_far_from_quarter_keeps_the_primary_order():
    g = games()
    a, shared = noisy(g, 0.100, 5)
    b = np.clip(0.1001 + shared + np.random.default_rng(6).normal(0, 0.05, len(g)), 0, None)
    d = sweep.choose(["l0.5", "l0"], [0.5, 0.0], [a, b], g)
    assert d["within_noise"]
    assert d["chosen"] == d["first"]


def test_same_inputs_same_decision():
    g = games()
    a, _ = noisy(g, 0.1, 7)
    b, _ = noisy(g, 0.1, 8)
    assert sweep.choose(["x", "y"], [0.1, 0.5], [a, b], g) == sweep.choose(["x", "y"], [0.1, 0.5], [a, b], g)
