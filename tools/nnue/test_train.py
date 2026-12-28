"""The PyTorch model against the export (random weights, CPU, no data: not a
training run). Skipped without torch (CI doesn't install it)."""
import numpy as np
import pytest

torch = pytest.importorskip("torch")

import dataset  # noqa: E402
import export  # noqa: E402
from train import Net  # noqa: E402


def random_features(n, seed):
    r = np.random.default_rng(seed)
    stm = np.full((n, 32), dataset.PAD, np.int16)
    nstm = np.full((n, 32), dataset.PAD, np.int16)
    for i in range(n):
        k = r.integers(2, 33)
        stm[i, :k] = r.choice(768, k, replace=False)
        nstm[i, :k] = r.choice(768, k, replace=False)
    return stm, nstm


def test_padding_adds_nothing():
    torch.manual_seed(0)
    m = Net()
    stm, nstm = random_features(50, 1)
    with torch.no_grad():
        inputs = export.bucketize(stm)
        acc = m.ft(torch.from_numpy(inputs)) + m.ft_bias
        w = m.ft.weight
        manual = torch.stack([w[[f for f in row if f != export.INPUTS]].sum(0) for row in inputs.tolist()]) + m.ft_bias
    assert torch.allclose(acc, manual, atol=1e-5)


def dequantized_cp(q, stm, nstm):
    """The float forward pass with the quantized weights scaled back."""
    w1 = np.vstack([q.w1 / export.QA, np.zeros((1, export.HIDDEN))])
    b1, w2 = q.b1 / export.QA, q.w2 / export.QB
    us = np.clip(b1 + w1[export.bucketize(stm)].sum(1), 0, 1)
    them = np.clip(b1 + w1[export.bucketize(nstm)].sum(1), 0, 1)
    return (us @ w2[:export.HIDDEN] + them @ w2[export.HIDDEN:] + q.b2 / (export.QA * export.QB)) * export.SCALE


def test_float_model_matches_the_quantized_reference():
    torch.manual_seed(1)
    m = Net()
    with torch.no_grad():
        m.ft.weight.uniform_(-0.3, 0.3)
        m.ft.weight[export.INPUTS].zero_()
        m.ft_bias.uniform_(-0.2, 0.8)
        m.out.weight.uniform_(-1.5, 1.5)
    stm, nstm = random_features(2000, 2)
    with torch.no_grad():
        float_cp = m(torch.from_numpy(stm).int(), torch.from_numpy(nstm).int()).double().numpy() * export.SCALE
    q = export.quantize(*m.float_weights())
    raw = export.reference_raw(q, stm, nstm)
    # The integers are exactly the float pass with the rounded weights: the
    # only difference from PyTorch is the rounding itself. (With this dense
    # random net that rounding costs about 23 cp on average, 15 of them
    # from w2's 1/64 steps; the trained net's figure is compare.py's.)
    exact = raw / (export.QA * export.QB) * export.SCALE
    assert np.abs(exact - dequantized_cp(q, stm, nstm)).max() < 1e-6
    assert np.abs(export.to_centipawns(raw) - exact).max() < 1  # truncation only
    # And the rounding is small against the values: the same net, not another.
    assert np.corrcoef(float_cp, exact)[0, 1] > 0.99
    # The two halves of w2 aren't swapped: swapping the inputs changes the output.
    cp_swapped = export.to_centipawns(export.reference_raw(q, nstm, stm))
    assert (cp_swapped != export.to_centipawns(raw)).mean() > 0.5


def test_clamp_keeps_each_weight_inside_int16():
    m = Net()
    with torch.no_grad():
        m.ft.weight.fill_(500.0)
        m.ft_bias.fill_(-500.0)
        m.out.weight.fill_(-500.0)
    m.clamp_weights()
    assert float(m.ft.weight.detach().max()) * export.QA <= 32767.5
    assert float(m.ft_bias.detach().min()) * export.QA >= -32767.5
    assert float(m.out.weight.detach().min()) * export.QB >= -32767.5
    # Each weight fits, but these sums don't: the export refuses the net.
    with pytest.raises(ValueError, match="accumulator"):
        export.quantize(*m.float_weights())


def test_gpu_bucketize_equals_numpy():
    """train.bucketize (torch) = export.bucketize (numpy), with kings in
    every square and padding."""
    from train import bucketize
    stm, _ = random_features(500, 3)
    r = np.random.default_rng(4)
    stm[:, 0] = export.OWN_KING + r.integers(0, 64, len(stm))  # one own king a row
    stm[:, 1:][stm[:, 1:] // 64 == 5] = 0  # no second one
    assert np.array_equal(bucketize(torch.from_numpy(stm)).numpy(), export.bucketize(stm))
