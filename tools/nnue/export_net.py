"""Export a trained net again from its float weights (model.pt), for
example after a quantization change. No training.

    python tools/nnue/export_net.py --name pilot-tiny

Writes the new ply-<sha8>.nnue next to the old one (which stays),
records the previous net and its comparison in settings.json
("previous_nets"; compare.json is kept as compare_<old net>.json), and
prints the margins.
"""
import argparse
import json
import sys
from pathlib import Path

import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import export  # noqa: E402
from train import CHESS_DATA, Net  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    a = ap.parse_args()
    d = CHESS_DATA / "nnue" / "nets" / a.name
    settings = json.loads((d / "settings.json").read_text())
    model = Net()
    model.load_state_dict(torch.load(d / "model.pt", map_location="cpu"))
    q = export.quantize(*model.float_weights())  # raises if anything could overflow
    data = export.to_bytes(q)
    name = f"ply-{export.sha8(data)}.nnue"
    if name == settings["net"]:
        print(f"unchanged: {name}")
        return
    (d / name).write_bytes(data)
    old = settings["net"]
    if (d / "compare.json").exists():
        (d / "compare.json").rename(d / f"compare_{Path(old).stem}.json")
    settings.setdefault("previous_nets", []).append(
        {"net": old, "qa": settings.get("qa", export.QA), "qb": settings.get("qb", 64),
         "compare": f"compare_{Path(old).stem}.json"})
    settings.update(net=name, qa=export.QA, qb=export.QB, export_margins=q.margins)
    (d / "settings.json").write_text(json.dumps(settings, indent=2) + "\n")
    print(f"exported {d / name} (QA {export.QA}, QB {export.QB}); previous: {old}")
    print("export margins:\n" + export.format_margins(q.margins))


if __name__ == "__main__":
    main()
