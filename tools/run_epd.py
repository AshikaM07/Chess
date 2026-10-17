"""Run a UCI engine on an EPD test suite with known solutions (bm / am).

Usage: python tools/run_epd.py SUITE.epd ENGINE (--depth N | --movetime MS) [--out FILE]

Each position is searched once ("ucinewgame" first, so no table carries
over). A position is solved if the engine's move is one of the "bm" moves,
or, for an "am" (avoid move) position, if it isn't one of the "am" moves.
Prints the solved count and, with --out, a per-position line (id, solved,
engine move, expected) for comparing two runs. Needs python-chess, which
turns the suite's SAN moves into the engine's UCI ones.

Fixed depth is deterministic and unaffected by machine load; fixed time is
what a tactical suite usually means, and depends on the machine's speed, so
run it on an idle machine and say so in the log.
"""
import argparse
import subprocess

import chess


def parse_suite(path):
    cases = []
    for line in open(path, encoding="utf-8"):
        line = line.strip()
        if not line:
            continue
        board, ops = chess.Board.from_epd(line)
        bm = [m.uci() for m in ops.get("bm", [])]
        am = [m.uci() for m in ops.get("am", [])]
        cases.append((ops.get("id", f"#{len(cases) + 1}"), board.fen(), bm, am))
    return cases


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("suite")
    ap.add_argument("engine")
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--depth", type=int)
    g.add_argument("--movetime", type=int)
    ap.add_argument("--out")
    a = ap.parse_args()

    cases = parse_suite(a.suite)
    go = f"go depth {a.depth}" if a.depth else f"go movetime {a.movetime}"
    proc = subprocess.Popen([a.engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    proc.stdin.write("uci\nisready\n")
    proc.stdin.flush()
    for line in proc.stdout:
        if line.startswith("readyok"):
            break

    solved, rows = 0, []
    for cid, fen, bm, am in cases:
        proc.stdin.write(f"ucinewgame\nposition fen {fen}\n{go}\n")
        proc.stdin.flush()
        move = None
        for line in proc.stdout:
            if line.startswith("bestmove"):
                move = line.split()[1]
                break
        ok = (move in bm) if bm else (move not in am)
        solved += ok
        rows.append(f"{cid}\t{'ok' if ok else '--'}\t{move}\t{'bm ' + ' '.join(bm) if bm else 'am ' + ' '.join(am)}")
    proc.stdin.write("quit\n")
    proc.stdin.flush()
    proc.wait()

    if a.out:
        with open(a.out, "w", encoding="utf-8") as f:
            f.write("\n".join(rows) + "\n")
    print(f"{a.suite}: {solved}/{len(cases)} solved ({go})")


if __name__ == "__main__":
    main()
