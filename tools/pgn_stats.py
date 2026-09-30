"""Per-engine move statistics from a fastchess PGN: which pieces each engine
moves, how often it undoes its own previous move (A->B then B->A), and how
games end. Used to test whether a change altered *what the engine plays*
(e.g. tie-breaking among equal-scored moves), not just how fast it searches."""
import re
import sys
from collections import Counter, defaultdict

pgn = open(sys.argv[1], encoding="utf-8", errors="replace").read()
games = re.split(r"\n\n(?=\[Event )", pgn)

piece_counts = defaultdict(Counter)
undo_counts = Counter()
move_totals = Counter()
results = defaultdict(Counter)

for g in games:
    hdr = dict(re.findall(r'^\[(\w+) "([^"]*)"\]', g, re.M))
    if "White" not in hdr:
        continue
    white, black = hdr["White"], hdr["Black"]
    body = g.split("\n\n", 1)[1] if "\n\n" in g else ""
    body = re.sub(r"\{[^}]*\}", " ", body)
    termination = hdr.get("Termination", "")
    res = hdr.get("Result", "*")
    for eng, won in ((white, res == "1-0"), (black, res == "0-1")):
        results[eng]["games"] += 1
        results[eng]["wins"] += won
        results[eng]["draws"] += res == "1/2-1/2"
    results["_all"][termination or "normal"] += 1

    side = "w"
    last_move = {"w": None, "b": None}
    for tok in body.split():
        if re.fullmatch(r"\d+\.\.\.", tok):
            side = "b"
            continue
        if re.fullmatch(r"\d+\.", tok):
            side = "w"
            continue
        if tok in ("1-0", "0-1", "1/2-1/2", "*"):
            break
        eng = white if side == "w" else black
        san = tok.rstrip("+#!?")
        if san.startswith("O-O"):
            kind = "castle"
        elif san[0] in "KQRBN":
            kind = san[0]
        else:
            kind = "P"
        piece_counts[eng][kind] += 1
        move_totals[eng] += 1

        # Undo detection for piece moves: destination square is the last two
        # characters; an undo returns to where the previous move started.
        m = re.search(r"([a-h][1-8])$", san.split("=")[0])
        dest = m.group(1) if m else None
        prev = last_move[side]
        if prev and kind == prev[0] and kind not in ("P", "castle") and dest == prev[2]:
            undo_counts[eng] += 1
        # Track origin approximately via the previous destination of the same
        # piece kind (SAN lacks origin squares; good enough for A->B->A).
        last_move[side] = (kind, dest, prev[1] if prev and prev[0] == kind else None)
        side = "b" if side == "w" else "w"

for eng in sorted(k for k in piece_counts):
    tot = move_totals[eng]
    kinds = ["P", "N", "B", "R", "Q", "K", "castle"]
    share = "  ".join(f"{k}:{100*piece_counts[eng][k]/tot:5.1f}%" for k in kinds)
    print(f"{eng:5s} moves={tot:6d}  {share}")
    print(f"      self-undo moves (A->B->A): {100*undo_counts[eng]/tot:.2f}%  "
          f"games={results[eng]['games']} wins={results[eng]['wins']} draws={results[eng]['draws']}")
print("terminations:", dict(results["_all"]))
