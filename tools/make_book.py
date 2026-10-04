"""Builds tools/openings_balanced.epd: a few hundred independently built,
roughly balanced opening positions, replacing the 30 hand-picked lines in
tools/openings.epd for SPRTs (see docs/LOG.md: games from the same opening
are correlated, which made the effective sample of a 30-opening SPRT
about 300-400 games regardless of its length).

Each position: 8 plies from the start, each ply a random choice among the
moves the engine rates within MARGIN cp of its best at depth 3 (varied,
but no nonsense); then kept only if a depth-7 search scores it within
+/- BALANCE cp and the side to move isn't in check. Duplicates dropped.
Deterministic for a given seed, engine and worker count.

Usage: python tools/make_book.py ENGINE OUT.epd [COUNT] [SEED] [WORKERS]
Needs python-chess.
"""
import multiprocessing
import random
import subprocess
import sys
import chess

PLIES, MARGIN, BALANCE, PICK_DEPTH, CHECK_DEPTH = 8, 50, 50, 3, 7
MATE = 100000


def score_of(proc, moves, depth):
    proc.stdin.write(f"ucinewgame\nposition startpos moves {' '.join(moves)}\ngo depth {depth}\n".replace(
        "moves \n", "\n"))
    proc.stdin.flush()
    score = 0
    for line in proc.stdout:
        if line.startswith("info depth"):
            f = line.split()
            i = f.index("score")
            score = int(f[i + 2]) if f[i + 1] == "cp" else (MATE if int(f[i + 2]) > 0 else -MATE)
        if line.startswith("bestmove"):
            return score  # from the side to move's point of view


def worker(args):
    engine, seed, attempts = args
    rng = random.Random(seed)
    proc = subprocess.Popen([engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    # A 1 MB table: every search starts with "ucinewgame" (so results don't
    # depend on what was searched before), and clearing the default 64 MB
    # table hundreds of times per position dominated the run.
    proc.stdin.write("setoption name Hash value 1\n")
    proc.stdin.flush()
    out = []
    for attempt in range(attempts):
        if attempt % 10 == 0:
            print(f"  worker {seed}: {attempt}/{attempts} tried, {len(out)} kept", flush=True)
        board, moves = chess.Board(), []
        for _ in range(PLIES):
            # Each candidate's score from the mover's view = -(score after it).
            scored = []
            for mv in board.legal_moves:
                s = -score_of(proc, moves + [mv.uci()], PICK_DEPTH)
                scored.append((s, mv))
            best = max(s for s, _ in scored)
            choice = rng.choice([mv for s, mv in scored if s >= best - MARGIN])
            board.push(choice)
            moves.append(choice.uci())
        if board.is_check() or board.is_game_over():
            continue
        s = score_of(proc, moves, CHECK_DEPTH)
        if abs(s) <= BALANCE:
            out.append(board.epd())
    proc.stdin.write("quit\n")
    proc.stdin.flush()
    proc.wait()
    return out


def main():
    engine, path = sys.argv[1], sys.argv[2]
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 500
    seed = int(sys.argv[4]) if len(sys.argv) > 4 else 20261004
    workers = int(sys.argv[5]) if len(sys.argv) > 5 else 16
    per_worker = count * 2 // workers + 1  # roughly half survive the balance check
    with multiprocessing.Pool(workers) as pool:
        batches = pool.map(worker, [(engine, seed + i, per_worker) for i in range(workers)])
    seen, book = set(), []
    for batch in batches:
        for epd in batch:
            if epd not in seen:
                seen.add(epd)
                book.append(epd)
    book = book[:count]
    with open(path, "w", newline="\n") as f:
        for i, epd in enumerate(book):
            f.write(f'{epd} id "balanced-{i:03d}";\n')
    print(f"{len(book)} positions written to {path} "
          f"({sum(len(b) for b in batches)} balanced candidates, {len(seen)} unique)")


if __name__ == "__main__":
    main()
