"""Search speed of one engine inside a match: total nodes / total time over
its moves in a range of games, from a fastchess PGN written with
`-pgnout ... nodes=true` (move comments like "{+0.25/7 0.198s, n=41234}").

Usage: python tools/match_nps.py GAMES.pgn ENGINE_NAME [FIRST [LAST]]

Games are counted in file order (fastchess appends each game as it
finishes), 0-based, FIRST inclusive and LAST exclusive; default all.
Prints one integer: nodes/second, or 0 if there were no timed moves.

This is what sprt.sh's throttling guard samples. A separate `bench` run
under match load measured the wrong thing on this hybrid CPU (6
performance + 8 efficiency cores): it ran on whichever core was free,
often an efficiency core or the busy twin of a hyperthreaded one, and
read 50-63% of its baseline while the match itself hadn't slowed at all
(docs/LOG.md, PVS). The base engine never changes during a run, so its
own speed in the games is exactly what throttling would show up in, and
thousands of moves average out where each one happened to be scheduled.
"""
import re
import sys

# No move at the time controls used here can take this long; one that does
# was frozen by a suspended machine (docs/LOG.md, 14c-1), and would wreck
# the average. sprt.sh aborts such a run anyway.
MAX_MOVE_SECONDS = 30.0

MOVE_COMMENT = re.compile(r"\{[^}]*?\s([\d.]+)s,[^}]*?\bn=(\d+)[^}]*\}")


def games(path):
    text = open(path, encoding="utf-8", errors="replace").read()
    parts = re.split(r"(?=^\[Event )", text, flags=re.M)
    return [p for p in parts if p.startswith("[Event ")]


def engine_nps(path, name, first=0, last=None):
    nodes = 0
    seconds = 0.0
    for game in games(path)[first:last]:
        white = re.search(r'^\[White "([^"]*)"\]', game, re.M)
        black = re.search(r'^\[Black "([^"]*)"\]', game, re.M)
        if not white or not black or name not in (white.group(1), black.group(1)):
            continue
        # Movetext only: comments alternate White, Black from the first
        # move (FEN openings can start with Black to move -- see below).
        body = game[game.rfind("]") + 1:]
        comments = MOVE_COMMENT.findall(body)
        fen = re.search(r'^\[FEN "[^"]*\s([wb])\s', game, re.M)
        black_first = fen is not None and fen.group(1) == "b"
        mine_parity = 0 if (white.group(1) == name) != black_first else 1
        for i, (secs, n) in enumerate(comments):
            if i % 2 == mine_parity:
                if float(secs) > MAX_MOVE_SECONDS:
                    continue  # a frozen move (the machine slept), not a search
                nodes += int(n)
                seconds += float(secs)
    return int(nodes / seconds) if seconds > 0 else 0


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    first = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    last = int(sys.argv[4]) if len(sys.argv) > 4 else None
    print(engine_nps(sys.argv[1], sys.argv[2], first, last))
