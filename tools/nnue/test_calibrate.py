"""The output-scale calibration (calibrate.py) on made-up evals, and the
scaling of a net's output layer. calibrate.py imports torch: skipped
without it."""
import numpy as np
import pytest

torch = pytest.importorskip("torch")

import calibrate  # noqa: E402
import dataset  # noqa: E402
import export  # noqa: E402
from train import Net  # noqa: E402


def made_up(true_k, n=50_000, noise_cp=40, seed=1):
    r = np.random.default_rng(seed)
    score = np.clip(r.normal(0, 300, n), -3000, 3000)
    ev = (score + r.normal(0, noise_cp, n)) / true_k  # an eval true_k times too small
    return ev, score


@pytest.mark.parametrize("true_k", [0.6, 1.0, 1.7])
def test_fit_finds_the_scale(true_k):
    ev, score = made_up(true_k)
    k = calibrate.fit_scale(ev, score)
    assert k == pytest.approx(true_k, rel=0.03)
    assert calibrate.wdl_loss(k, ev, score) <= calibrate.wdl_loss(1.0, ev, score)
    assert calibrate.cp_slope(ev, score) == pytest.approx(true_k, rel=0.03)


def test_noise_free_fit_is_exact():
    score = np.linspace(-900, 900, 1001)
    assert calibrate.fit_scale(score / 0.7, score) == pytest.approx(0.7, abs=1e-4)


def test_scaling_the_output_layer_scales_the_eval():
    torch.manual_seed(3)
    model = Net()
    with torch.no_grad():
        model.out.weight.normal_(0, 0.3)
        model.out.bias.fill_(0.05)
    feats = np.full((4, 32), dataset.PAD, np.int16)
    feats[:, :5] = np.arange(20).reshape(4, 5) * 37
    before = calibrate.float_eval_cp(model, feats, feats[::-1].copy())
    calibrate.scale_output(model, 0.62)
    after = calibrate.float_eval_cp(model, feats, feats[::-1].copy())
    assert after == pytest.approx(0.62 * before, rel=1e-5, abs=1e-4)
    # The first layer is untouched: only w2 and b2 carry the factor.
    W1, b1, w2, b2 = model.float_weights()
    assert export.quantize(W1, b1, w2, b2).margins["accumulator"]["worst"] > 0
