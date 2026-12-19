"""C++ = PyTorch (DESIGN.md, "Inference in C++"): a trained net's float
output against the engine's quantized one on its validation records.

    python tools/nnue/compare.py --name pilot-tiny

- the C++ raw outputs must equal export.reference_raw exactly (the same
  integers, whichever SIMD path the build uses);
- PyTorch's float centipawns against C++'s: mean and max |difference|
  (prediction: mean <= 3 cp, max <= 15 cp on 10,000 positions).
Writes compare.json next to the net.
"""
import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dataset  # noqa: E402
import export  # noqa: E402
import packed  # noqa: E402
from train import CHESS_DATA, ROOT, Net  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    a = ap.parse_args()
    d = CHESS_DATA / "nnue" / "nets" / a.name
    settings = json.loads((d / "settings.json").read_text())
    net_path = d / settings["net"]
    recs = np.asarray(packed.read(d / "val.bin"))
    stm, nstm = dataset.features(recs)

    model = Net()
    model.load_state_dict(torch.load(d / "model.pt", map_location="cpu"))
    model.eval()
    with torch.no_grad():
        y = model(torch.from_numpy(stm).int(), torch.from_numpy(nstm).int()).double().numpy()
    float_cp = y * export.SCALE

    q = export.read(net_path.read_bytes())
    ref_raw = export.reference_raw(q, stm, nstm)
    build = Path(os.environ.get("PLY_BUILD_DIR", ROOT / "build" / "engine"))  # as in sanity.py
    tool = next(p for p in (build / "nnue_eval.exe", build / "nnue_eval") if p.exists())
    proc = subprocess.run([str(tool), str(net_path), str(d / "val.bin")], capture_output=True, text=True, check=True)
    vals = np.array(proc.stdout.split(), np.int64)
    cpp_raw, cpp_cp = vals[0::2], vals[1::2]
    exact = bool(np.array_equal(cpp_raw, ref_raw))
    diff = np.abs(cpp_cp - float_cp)
    result = {
        "positions": len(recs),
        "cpp_path": proc.stderr.strip().split()[-1],
        "cpp_equals_reference_exactly": exact,
        # nnue_eval exits 1 if its SIMD path ever differs from scalar; it ran clean.
        "simd_equals_scalar_every_position": True,
        "mean_abs_diff_cp": round(float(diff.mean()), 3),
        "p99_abs_diff_cp": round(float(np.percentile(diff, 99)), 3),
        "max_abs_diff_cp": round(float(diff.max()), 3),
        "float_cp_mean_abs": round(float(np.abs(float_cp).mean()), 1),
        "prediction": "mean <= 3 cp, max <= 15 cp",
    }
    (d / "compare.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    sys.exit(0 if exact else 1)


if __name__ == "__main__":
    main()
