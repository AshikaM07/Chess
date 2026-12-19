"""Quick sanity checks of a trained net, through the engine's own inference
(nnue_eval). Not a strength test.

    python tools/nnue/sanity.py --name main-l0.1

- material: the start position minus one piece (White to move), for each
  piece type, both colours: how much the net thinks it is worth;
- colour symmetry: 1,000 validation positions and their mirror images
  (board flipped, colours and side to move swapped) must evaluate the same;
- the net's eval against the search's score on the 10,000 validation
  positions: correlation and mean |difference|.
Writes sanity.json next to the net.
"""
import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import packed  # noqa: E402
from train import CHESS_DATA, ROOT  # noqa: E402

# The engine tools: PLY_BUILD_DIR (as in the tests) for an experiment build
# of another hidden size (export.HIDDEN); the main build otherwise.
BUILD = Path(os.environ.get("PLY_BUILD_DIR", ROOT / "build" / "engine"))
START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR"
# (name, square index in the FEN's rank-8-first board string terms)
REMOVE = {"queen": ("d1", "d8"), "rook": ("a1", "a8"), "bishop": ("c1", "c8"),
          "knight": ("b1", "b8"), "pawn": ("e2", "e7")}


def tool(name):
    return next(str(p) for p in (BUILD / f"{name}.exe", BUILD / name) if p.exists())


def without(square: str) -> str:
    rows = START.split("/")
    file, rank = "abcdefgh".index(square[0]), int(square[1])
    row = list("".join("1" * int(c) if c.isdigit() else c for c in rows[8 - rank]))
    row[file] = "1"
    packed_row, n = "", 0
    for c in row:
        if c == "1":
            n += 1
        else:
            packed_row += (str(n) if n else "") + c
            n = 0
    rows[8 - rank] = packed_row + (str(n) if n else "")
    return "/".join(rows)


def mirror(fen: str) -> str:
    board, stm, castling, ep, half, full = fen.split()
    rows = [r.swapcase() for r in reversed(board.split("/"))]
    cas = "".join(c for c in "KQkq" if c in castling.swapcase()) or "-"
    ep = "-" if ep == "-" else ep[0] + ("6" if ep[1] == "3" else "3")
    return f"{'/'.join(rows)} {'b' if stm == 'w' else 'w'} {cas} {ep} {half} {full}"


def evaluate(net: Path, fens, work: Path):
    src, rec = work / "sanity_in.txt", work / "sanity_in.bin"
    src.write_text("".join(f"{f} | 0 | d\n" for f in fens))
    subprocess.run([tool("datagen"), "encode", str(src), str(rec)], check=True, capture_output=True)
    out = subprocess.run([tool("nnue_eval"), str(net), str(rec)], check=True, capture_output=True, text=True)
    src.unlink()
    rec.unlink()
    return np.array(out.stdout.split()[1::2], np.int64)  # centipawns, side to move


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    a = ap.parse_args()
    d = CHESS_DATA / "nnue" / "nets" / a.name
    net = d / json.loads((d / "settings.json").read_text())["net"]

    fens = [f"{START} w KQkq - 0 1"]
    for sq_w, sq_b in REMOVE.values():
        fens += [f"{without(sq_w)} w KQkq - 0 1", f"{without(sq_b)} w KQkq - 0 1"]
    ev = evaluate(net, fens, d)
    start = int(ev[0])
    material = {}
    for i, name in enumerate(REMOVE):
        ours, theirs = int(ev[1 + 2 * i]), int(ev[2 + 2 * i])
        material[name] = {"white_missing": start - ours, "black_missing": theirs - start,
                          "average": round(((start - ours) + (theirs - start)) / 2)}

    recs = np.asarray(packed.read(d / "val.bin"))
    sample = [packed.to_fen(r) for r in recs[:1000]]
    sym = evaluate(net, sample, d) == evaluate(net, [mirror(f) for f in sample], d)

    out = subprocess.run([tool("nnue_eval"), str(net), str(d / "val.bin")], check=True, capture_output=True, text=True)
    net_cp = np.array(out.stdout.split()[1::2], np.float64)
    score, _ = packed.to_side_to_move(recs)
    result = {
        "start_position_cp": start,
        "material_cp": material,
        "colour_symmetry": f"{int(sym.sum())} of {len(sym)} equal",
        "corr_with_search_score": round(float(np.corrcoef(net_cp, score)[0, 1]), 4),
        "mean_abs_diff_from_search_cp": round(float(np.abs(net_cp - score).mean()), 1),
        "positions": len(recs),
    }
    (d / "sanity.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    sys.exit(0 if sym.all() else 1)


if __name__ == "__main__":
    main()
