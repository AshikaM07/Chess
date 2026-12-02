"""Running tally for Phase 2's "done when" check (Weeks 16-17): 10,000 games
by main (1168e89) with 0 illegal moves and 0 crashes.

    python tools/gauntlet/tally.py TALLY.json add LABEL PGN [PGN ...]
    python tools/gauntlet/tally.py TALLY.json show

`add` reads fastchess PGNs (games where our engine played; the tally
doesn't care which side) and records one entry per LABEL: games, and how
each ended by its Termination tag. A LABEL already in the tally is
replaced, so re-adding a finished run is safe. fastchess writes
"normal" for mates, stalemates and draw rules, "time forfeit" for flag
falls, "illegal move" for an illegal move, and "abandoned" / "stall" for
an engine that crashed or stopped answering. Anything other than normal
or adjudication is listed by name.
"""
import json
import re
import sys
from collections import Counter

CRASH = ("abandoned", "stall", "disconnect", "crash")


def read(pgns):
    c = Counter()
    for p in pgns:
        text = open(p, encoding="utf-8").read()
        c["games"] += text.count("[Event ")
        for t in re.findall(r'\[Termination "([^"]*)"', text):
            c["term:" + t] += 1
    return c


def summary(t):
    total = Counter()
    for e in t["runs"].values():
        total.update(e)
    illegal = sum(v for k, v in total.items() if k.startswith("term:") and "illegal" in k)
    crash = sum(v for k, v in total.items() if k.startswith("term:") and any(w in k for w in CRASH))
    time = sum(v for k, v in total.items() if k.startswith("term:") and "time" in k)
    other = {k[5:]: v for k, v in total.items() if k.startswith("term:") and k[5:] not in ("normal", "adjudication")
             and "illegal" not in k and "time" not in k and not any(w in k for w in CRASH)}
    return {"games": total["games"], "illegal_moves": illegal, "crashes": crash, "time_losses": time,
            "other_terminations": other}


def main():
    path, cmd = sys.argv[1], sys.argv[2]
    try:
        t = json.load(open(path, encoding="utf-8"))
    except FileNotFoundError:
        t = {"target": 10000, "engine": "main 1168e89", "runs": {}}
    if cmd == "add":
        t["runs"][sys.argv[3]] = dict(read(sys.argv[4:]))
    t["total"] = summary(t)
    json.dump(t, open(path, "w", encoding="utf-8"), indent=1)
    for label, e in t["runs"].items():
        print(f"{label}: {e['games']} games, " + ", ".join(f"{k[5:]} {v}" for k, v in e.items() if k.startswith("term:")))
    s = t["total"]
    print(f"TOTAL: {s['games']} / {t['target']} games; illegal {s['illegal_moves']}, crashes {s['crashes']}, "
          f"time losses {s['time_losses']}, other {s['other_terminations'] or 'none'}")


if __name__ == "__main__":
    main()
