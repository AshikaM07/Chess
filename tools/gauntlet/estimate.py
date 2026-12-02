"""Gauntlet rating estimate (Weeks 16-17): our engine vs. anchors with fixed
CCRL Blitz ratings.

    python tools/gauntlet/estimate.py anchors.json DIR [DIR ...]

anchors.json maps each anchor's directory name to {"name", "elo", "err"}
(err = CCRL's 95% +/-). Each DIR is an anchor's match directory holding
sprt_games.pgn, with our engine named "new" and the anchor "base".

Prints, for each anchor: games, W/L/D, score, and the performance rating
(anchor Elo + the logistic Elo difference of the score) with a 95% range
from a bootstrap over game pairs (one opening, both colours: the two games
are correlated, so pairs are the independent unit). Then the maximum-
likelihood rating over all anchors at once, with two 95% ranges: game
noise only, and game noise plus the anchors' own CCRL uncertainty (each
bootstrap round also draws every anchor's rating from N(elo, err/1.96)).

Not included, and stated with the result instead: the transfer from
CCRL's conditions (2'+1" on their hardware) to ours (10+0.1 here).
"""
import json
import math
import os
import random
import re
import sys

RESULT = {"1-0": 1.0, "0-1": 0.0, "1/2-1/2": 0.5}


def pairs_of(pgn):
    """Our score in each game, grouped into opening pairs (FEN order)."""
    games = open(pgn, encoding="utf-8").read().split("[Event ")[1:]
    by_fen = {}
    for g in games:
        white = re.search(r'\[White "([^"]+)"', g).group(1)
        res = re.search(r'\[Result "([^"]+)"', g).group(1)
        if res not in RESULT:
            continue
        m = re.search(r'\[FEN "([^"]+)"', g)
        fen = m.group(1) if m else "start"
        s = RESULT[res] if white == "new" else 1.0 - RESULT[res]
        by_fen.setdefault(fen, []).append(s)
    return list(by_fen.values())


def elo_diff(score):
    score = min(max(score, 1e-3), 1 - 1e-3)
    return -400 * math.log10(1 / score - 1)


def expected(r, ra):
    return 1 / (1 + 10 ** ((ra - r) / 400))


def ml_rating(data, ratings):
    """data: list of (points, games) per anchor; solve sum(points - n*E) = 0."""
    lo, hi = -1000.0, 5000.0
    for _ in range(100):
        mid = (lo + hi) / 2
        f = sum(p - n * expected(mid, ra) for (p, n), ra in zip(data, ratings))
        lo, hi = (mid, hi) if f > 0 else (lo, mid)
    return (lo + hi) / 2


def pct(xs, q):
    xs = sorted(xs)
    return xs[min(len(xs) - 1, max(0, int(q * len(xs))))]


def main():
    anchors = json.load(open(sys.argv[1], encoding="utf-8"))
    rng = random.Random(16)
    B = 4000
    rows, all_pairs, ratings, errs = [], [], [], []
    for d in sys.argv[2:]:
        key = os.path.basename(os.path.normpath(os.path.dirname(d) if d.endswith("main") else d))
        a = anchors[key]
        pairs = pairs_of(os.path.join(d, "sprt_games.pgn"))
        flat = [s for p in pairs for s in p]
        w, l = flat.count(1.0), flat.count(0.0)
        dr = len(flat) - w - l
        score = sum(flat) / len(flat)
        boot = []
        for _ in range(B):
            sample = [s for _ in pairs for s in rng.choice(pairs)]
            boot.append(a["elo"] + elo_diff(sum(sample) / len(sample)))
        perf = a["elo"] + elo_diff(score)
        rows.append((a["name"], a["elo"], a["err"], len(flat), w, l, dr, score, perf, pct(boot, 0.025), pct(boot, 0.975)))
        all_pairs.append(pairs)
        ratings.append(a["elo"])
        errs.append(a["err"])
    print("| Anchor | CCRL Blitz | Games | W / L / D | Score | Performance (95% range) |")
    print("|---|---|---|---|---|---|")
    for name, elo, err, n, w, l, dr, score, perf, lo, hi in rows:
        print(f"| {name} | {elo} ± {err} | {n} | {w} / {l} / {dr} | {100*score:.1f}% | {perf:.0f} ({lo:.0f} .. {hi:.0f}) |")
    data = [(sum(s for p in ps for s in p), sum(len(p) for p in ps)) for ps in all_pairs]
    est = ml_rating(data, ratings)
    noise, both = [], []
    for _ in range(B):
        d = []
        for ps in all_pairs:
            sample = [s for _ in ps for s in rng.choice(ps)]
            d.append((sum(sample), len(sample)))
        noise.append(ml_rating(d, ratings))
        both.append(ml_rating(d, [r + rng.gauss(0, e / 1.96) for r, e in zip(ratings, errs)]))
    print()
    print(f"ML estimate: {est:.0f}; 95% range, game noise: {pct(noise, 0.025):.0f} .. {pct(noise, 0.975):.0f}; "
          f"with anchor uncertainty: {pct(both, 0.025):.0f} .. {pct(both, 0.975):.0f}")


if __name__ == "__main__":
    main()
