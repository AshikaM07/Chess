#include "perft.h"

bool perftVerifyZobrist(Board &board, int depth) {
    if (board.hash() != board.computeZobristHash()) {
        std::cout << "[ZOBRIST MISMATCH] incremental=" << board.hash()
                   << " recomputed=" << board.computeZobristHash()
                   << " fen=" << board.toFEN() << "\n";
        return false;
    }
    if (depth == 0) return true;

    for (const Move &m : board.generateLegalMoves()) {
        board.makeMove(m);
        bool ok = perftVerifyZobrist(board, depth - 1);
        board.unmakeMove();
        if (!ok) return false;
    }
    return true;
}
