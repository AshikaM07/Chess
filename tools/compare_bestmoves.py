"""Compare the move two or more UCI engines play at a fixed depth, position
by position, over the bench positions.

Usage: python tools/compare_bestmoves.py [--no-newgame] [--fens FILE] DEPTH ENGINE1 ENGINE2 [...]

Positions default to the 50 bench positions; --fens takes one FEN per
line instead. That matters: the bench positions are mostly imbalanced
(44 come from a random-move game), so they rarely contain the equal-score
ties that move-ordering changes act on. Positions sampled from real games
are the fairer test for that.

The first engine is the reference; for each other engine this reports how
many of the positions it plays a different move in. A fixed-depth search
is deterministic, so this separates "changes which move is played" from
"changes how fast it gets there", which an SPRT can't. Engines are driven
interactively (wait for each bestmove before the next go), since a new
"go" stops any search still running. Each position starts with
"ucinewgame" (unless --no-newgame), so an engine with a transposition
table or a history table can't carry state
from one unrelated position into the next. Also reports each engine's
total nodes (from its last "info depth" line per position).
"""
import re
import subprocess
import sys
from pathlib import Path

BENCH_HEADER = Path(__file__).resolve().parent.parent / "engine" / "src" / "bench_positions.h"


def bench_fens():
    return re.findall(r'^\s*"([^"]+)",\s*$', BENCH_HEADER.read_text(), re.M)


def best_moves(engine, fens, depth, newgame=True):
    proc = subprocess.Popen([engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    moves, nodes = [], 0
    for fen in fens:
        prefix = "ucinewgame\n" if newgame else ""
        proc.stdin.write(f"{prefix}position fen {fen}\ngo depth {depth}\n")
        proc.stdin.flush()
        last_nodes = 0
        for line in proc.stdout:
            if line.startswith("info depth"):
                fields = line.split()
                last_nodes = int(fields[fields.index("nodes") + 1])
            if line.startswith("bestmove"):
                moves.append(line.split()[1])
                nodes += last_nodes
                break
    proc.stdin.write("quit\n")
    proc.stdin.flush()
    proc.wait()
    return moves, nodes


def main():
    args = sys.argv[1:]
    fens = None
    newgame = True
    if args[0] == "--no-newgame":
        newgame = False
        args = args[1:]
    if args[0] == "--fens":
        fens = [l.strip() for l in Path(args[1]).read_text().splitlines() if l.strip()]
        args = args[2:]
    depth = int(args[0])
    engines = args[1:]
    fens = fens or bench_fens()
    results = {e: best_moves(e, fens, depth, newgame) for e in engines}
    ref = engines[0]
    print(f"depth {depth}, {len(fens)} positions, reference: {Path(ref).name}")
    for e in engines:
        print(f"  {Path(e).name:20s} {results[e][1]:>12,} nodes")
    for e in engines[1:]:
        diff = [i for i, (a, b) in enumerate(zip(results[ref][0], results[e][0])) if a != b]
        print(f"  {Path(e).name:20s} plays a different move in {len(diff):2d}/{len(fens)} positions"
              + (f"  (positions {diff})" if diff else ""))


if __name__ == "__main__":
    main()
