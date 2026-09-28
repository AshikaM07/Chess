#pragma once
#include <array>
#include <string>
#include <vector>
#include "types.h"

// Castling rights bits
constexpr int WK_CASTLE = 1;
constexpr int WQ_CASTLE = 2;
constexpr int BK_CASTLE = 4;
constexpr int BQ_CASTLE = 8;

// Irreversible state needed to unmake a move
struct UndoInfo {
    char captured = EMPTY_SQ;
    int castlingRights = 0;
    Square epSquare = NO_SQUARE;
    int halfmoveClock = 0;
    uint64_t zobristHash = 0;
    Move move;
};

class Board {
public:
    Board();

    void setStartPos();
    bool setFromFEN(const std::string &fen);
    std::string toFEN() const;

    char pieceAt(Square s) const { return squares_[s]; }
    Color sideToMove() const { return sideToMove_; }
    Square epSquare() const { return epSquare_; }
    int castlingRights() const { return castlingRights_; }
    uint64_t hash() const { return zobristHash_; }
    // Recomputes the hash from scratch by scanning the whole board; used only
    // to test that the incremental makeMove/unmakeMove updates stay correct.
    uint64_t computeZobristHash() const;

    // Pseudo-legal moves: obey piece movement rules but may leave own king in check.
    std::vector<Move> generatePseudoLegalMoves() const;
    // Legal moves: pseudo-legal moves filtered to those that don't leave own king in check.
    // Non-const: tests legality by making/unmaking each move on this board (restored before return).
    std::vector<Move> generateLegalMoves();

    void makeMove(const Move &m);
    void unmakeMove();

    bool isSquareAttacked(Square s, Color bySide) const;
    bool inCheck(Color side) const;
    Square kingSquare(Color side) const;

    void print() const;

private:
    std::array<char, 64> squares_;
    Color sideToMove_;
    int castlingRights_;
    Square epSquare_;
    int halfmoveClock_;
    int fullmoveNumber_;
    uint64_t zobristHash_;

    std::vector<UndoInfo> history_;

    static Color colorOf(char piece);
    static PieceType typeOf(char piece);
    bool isFriendly(char piece, Color side) const;

    void genPawnMoves(Square s, std::vector<Move> &out) const;
    void genKnightMoves(Square s, std::vector<Move> &out) const;
    void genSlidingMoves(Square s, PieceType pt, std::vector<Move> &out) const;
    void genKingMoves(Square s, std::vector<Move> &out) const;

    void addPawnMove(Square from, Square to, bool isCapture, std::vector<Move> &out) const;
};
