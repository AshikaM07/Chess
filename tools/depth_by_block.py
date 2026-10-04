"""Average search depth and time per move per block of games, from a
fastchess PGN's "{score/depth time}" comments, plus the new engine's score
per block. A depth drop between blocks at the same time per move means
the machine slowed mid-run (thermal throttling): flagged when any block
is more than 0.5 ply below the first. Standard library only.

Usage: python tools/depth_by_block.py GAMES.pgn [BLOCK]
"""
import re
import sys

block = int(sys.argv[2]) if len(sys.argv) > 2 else 500
games, current = [], None
comment = re.compile(r"\{\s*[-+]?[^/\s]+/(\d+)\s+([\d.]+)s")
with open(sys.argv[1], encoding="utf-8", errors="replace") as fh:
    for line in fh:
        if line.startswith("[White "):
            current = {"new_white": '"new"' in line, "depths": [], "times": [], "result": None}
            games.append(current)
        elif line.startswith("[Result ") and current is not None:
            current["result"] = line.split('"')[1]
        elif current is not None and not line.startswith("["):
            for d, t in comment.findall(line):
                current["depths"].append(int(d))
                current["times"].append(float(t))

def score(g):
    r = g["result"]
    if r == "1/2-1/2":
        return 0.5
    return 1.0 if (r == "1-0") == g["new_white"] else 0.0

first, flagged = None, False
for i in range(0, len(games), block):
    seg = [g for g in games[i:i + block] if g["depths"] and g["result"] in ("1-0", "0-1", "1/2-1/2")]
    if not seg:
        continue
    d = sum(sum(g["depths"]) for g in seg) / sum(len(g["depths"]) for g in seg)
    t = sum(sum(g["times"]) for g in seg) / sum(len(g["times"]) for g in seg)
    first = d if first is None else first
    drop = first - d
    mark = "  <-- more than 0.5 ply below the first block" if drop > 0.5 else ""
    flagged |= drop > 0.5
    print(f"games {i:5d}-{i + len(seg) - 1:5d}: depth {d:.2f}, time/move {t:.3f}s, "
          f"new scored {100 * sum(score(g) for g in seg) / len(seg):.1f}%{mark}")
if flagged:
    print("WARNING: search depth dropped mid-run -- the machine slowed; treat the result as suspect.")
