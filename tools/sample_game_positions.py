"""Sample positions from real engine games, for tests that should run on
the positions the engine actually meets rather than only the 50 bench
positions (44 of which come from one random-move game).

Usage: python tools/sample_game_positions.py GAMES.pgn COUNT SEED > out.epd

One position per game, from a uniformly random ply between move 10 and
move 60 (or the game's end), skipping positions where the side to move is
in check or has no legal moves. Duplicates (same FEN up to the move
counters) are dropped. Needs python-chess.
"""
import random
import sys

import chess
import chess.pgn


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    path, count, seed = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    rng = random.Random(seed)
    games = []
    with open(path, encoding="utf-8", errors="replace") as f:
        while (game := chess.pgn.read_game(f)) is not None:
            games.append(game)
    rng.shuffle(games)

    seen, out = set(), []
    for game in games:
        board = game.board()
        positions = []
        for move in game.mainline_moves():
            board.push(move)
            if 20 <= board.ply() <= 120 and not board.is_check() and any(board.legal_moves):
                positions.append(board.fen())
        if not positions:
            continue
        fen = rng.choice(positions)
        key = " ".join(fen.split()[:4])
        if key in seen:
            continue
        seen.add(key)
        out.append(fen)
        if len(out) == count:
            break
    for fen in out:
        print(fen)


if __name__ == "__main__":
    main()
