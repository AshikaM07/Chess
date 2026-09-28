#include "perft.h"
#include <iostream>

uint64_t perft(Board &board, int depth) {
    if (depth == 0) return 1;

    std::vector<Move> moves = board.generateLegalMoves();
    if (depth == 1) return moves.size();

    uint64_t nodes = 0;
    for (const Move &m : moves) {
        board.makeMove(m);
        nodes += perft(board, depth - 1);
        board.unmakeMove();
    }
    return nodes;
}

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

uint64_t perftDivide(Board &board, int depth) {
    uint64_t total = 0;
    for (const Move &m : board.generateLegalMoves()) {
        board.makeMove(m);
        uint64_t nodes = perft(board, depth - 1);
        board.unmakeMove();
        std::cout << moveToUCI(m) << ": " << nodes << "\n";
        total += nodes;
    }
    std::cout << "Total: " << total << "\n";
    return total;
}
