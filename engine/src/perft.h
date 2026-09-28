#pragma once
#include <cstdint>
#include <iostream>
#include <vector>
#include "board.h"
#include "types.h"

// Templated on the board type (Board, the mailbox array, or BitBoard) so
// the exact same counting/timing code runs against either -- see
// docs/DESIGN.md's "perft_test.exe is a benchmark tool" entry for why that
// matters: it's what makes the Week 6 array-vs-bitboard nps comparison in
// docs/LOG.md an apples-to-apples one. Both board types expose the same
// shape (generateLegalMoves/makeMove/unmakeMove), which is all this needs.

// Counts leaf nodes at exactly `depth` plies from the current position.
template <typename BoardT>
uint64_t perft(BoardT &board, int depth) {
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

// Like perft, but prints the node count contributed by each legal root move
// (useful for diffing against a known-good engine to localize a movegen bug).
template <typename BoardT>
uint64_t perftDivide(BoardT &board, int depth) {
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

// Walks the same tree as perft, but at every node checks that the
// incrementally maintained Zobrist hash matches one recomputed from
// scratch. Returns false (and prints the offending position's FEN) on the
// first mismatch, which pinpoints exactly which move's make/unmake hash
// update is wrong -- a bug perft's node counts alone can't reveal. Works
// on either board type: both expose hash()/computeZobristHash().
template <typename BoardT>
bool perftVerifyZobrist(BoardT &board, int depth) {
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
