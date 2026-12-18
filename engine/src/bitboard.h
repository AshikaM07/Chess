#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "nnue.h"
#include "types.h"

// Irreversible state needed to unmake a move, mirroring board.h's UndoInfo
// but with `captured` as a Piece index instead of a FEN letter.
struct BBUndoInfo {
    Piece captured = NO_PIECE;
    int castlingRights = 0;
    Square epSquare = NO_SQUARE;
    int halfmoveClock = 0;
    uint64_t zobristHash = 0;
    Move move;
};

// Same position, same interface shape as Board (generatePseudoLegalMoves,
// generateLegalMoves, makeMove, unmakeMove, isSquareAttacked, ...) so
// perft<BoardT>() in perft.h works unmodified on either -- but backed by 12
// uint64_t bitboards (one per piece/color) plus occupancy, instead of a
// 64-entry char array. See DESIGN.md for why both exist side by side.
class BitBoard {
public:
    BitBoard();

    void setStartPos();
    bool setFromFEN(const std::string &fen);
    std::string toFEN() const;

    Piece pieceAt(Square s) const;
    uint64_t pieceBB(Piece p) const { return pieces_[p]; }
    Color sideToMove() const { return sideToMove_; }
    Square epSquare() const { return epSquare_; }
    int castlingRights() const { return castlingRights_; }
    uint64_t hash() const { return zobristHash_; }
    // Recomputes the hash from scratch by scanning the whole board; used only
    // to test that the incremental makeMove/unmakeMove updates stay correct.
    uint64_t computeZobristHash() const;

    std::vector<Move> generatePseudoLegalMoves() const;
    std::vector<Move> generateLegalMoves();

    // The pre-Week-8 algorithm (generate pseudo-legal, then make/test
    // inCheck/unmake each candidate), kept only so
    // bitboard_differential_test.cpp can cross-check the pin/check-mask
    // generator above against it, move-for-move, at every node down to a
    // few plies -- not perft's aggregate counts, which two movegen bugs
    // could cancel out in and still pass. Not used anywhere else; slower
    // on purpose, since simple-and-obviously-correct is the point.
    std::vector<Move> generateLegalMovesReference();

    void makeMove(const Move &m);
    void unmakeMove();
    // A "pass" for null-move pruning: flips the side to move and clears the
    // en passant square, nothing else. Never legal in chess -- search only,
    // and never while in check. Must be undone with unmakeNullMove(), not
    // unmakeMove().
    void makeNullMove();
    void unmakeNullMove();

    // True if the current position, with the same side to move, occurred
    // earlier since the last irreversible move (capture, pawn move, or a
    // null move, which resets the halfmove clock): the search's draw by
    // repetition. Covers the game history before the search too, since the
    // UCI "position ... moves" sequence is made with makeMove.
    bool isRepetition() const;
    // How many times the current position occurred earlier in the game,
    // the way the rules count it for threefold repetition (2 = this is the
    // third time): same placement, side to move and castling rights, and an
    // en-passant square only when an en-passant capture is legal. The hash
    // marks every double pawn push, so isRepetition() (the search's twofold
    // check) can miss a repetition this one finds. For the app's game-end
    // status ("legalmoves"); the search doesn't use it.
    int repetitionCount() const;
    // True only for the material balances where no sequence of legal moves
    // can ever mate: K vs K, K+B vs K, K+N vs K, and K+B vs K+B with both
    // bishops on the same colour (Week 14c). Anything merely "probably
    // drawn" (K+N+N vs K, opposite-coloured bishops) is false.
    bool isInsufficientMaterial() const;
    int halfmoveClock() const { return halfmoveClock_; }
    // True if the last move made was a null move (its undo record holds the
    // default Move, a1a1, which no real move can be).
    bool lastMoveWasNull() const { return !history_.empty() && history_.back().move == Move{}; }

    bool isSquareAttacked(Square s, Color bySide) const;
    // Every piece of either color attacking `s`, with sliders' rays
    // computed through `occupied` instead of the real occupancy -- so SEE
    // can remove pieces as they capture and see the x-ray attackers behind
    // them. Pseudo-legal: pinned pieces still count.
    uint64_t attackersTo(Square s, uint64_t occupied) const;
    uint64_t occupied() const { return allOccupancy_; }
    // Squares a knight on `s` attacks (the precomputed table movegen uses).
    static uint64_t knightAttacksFrom(Square s);
    bool inCheck(Color side) const;
    Square kingSquare(Color side) const;

    void print() const;

    // NNUE (DESIGN.md, "NNUE in the search"). With a net attached, the
    // board keeps an accumulator stack: makeMove pushes a copy of the top
    // and updates it through addPiece/removePiece/movePiece, unmakeMove pops
    // it. Attaching (or setting a FEN while attached) refreshes from
    // scratch; nullptr detaches. Without a net nothing of this runs.
    void attachNet(const NNUE::Network *net);
    const NNUE::Network *net() const { return net_; }
    // The net's eval of this position in centipawns, side to move's view.
    // Only with a net attached.
    int evaluateNnue() const;
    // The top of the stack, for tests (incremental = refresh).
    const NNUE::Accumulator &accumulator() const;

private:
    const NNUE::Network *net_ = nullptr;
    // One entry per move made since attaching, plus the base.
    std::vector<NNUE::Accumulator> accStack_;
    void refreshAccumulator();

    std::array<uint64_t, 12> pieces_{};  // indexed by Piece (WHITE_PAWN..BLACK_KING)
    std::array<uint64_t, 2> occupancy_{};  // indexed by Color
    uint64_t allOccupancy_ = 0;

    Color sideToMove_ = WHITE;
    int castlingRights_ = 0;
    Square epSquare_ = NO_SQUARE;
    int halfmoveClock_ = 0;
    int fullmoveNumber_ = 1;
    uint64_t zobristHash_ = 0;

    std::vector<BBUndoInfo> history_;

    void addPiece(Piece p, Square s);
    void removePiece(Piece p, Square s);
    void movePiece(Piece p, Square from, Square to);
    void syncOccupancy();

    void genPawnMoves(Color side, std::vector<Move> &out) const;
    void genKnightMoves(Color side, std::vector<Move> &out) const;
    void genKingMoves(Color side, std::vector<Move> &out) const;
    void genSlidingMoves(Color side, PieceType pt, std::vector<Move> &out) const;
};
