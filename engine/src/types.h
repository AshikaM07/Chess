#pragma once
#include <cstdint>
#include <string>

// Square indices: a1=0, b1=1, ..., h1=7, a2=8, ..., h8=63
using Square = int;

constexpr int NO_SQUARE = -1;

enum Color { WHITE = 0, BLACK = 1, COLOR_NONE = 2 };

enum PieceType { PAWN = 0, KNIGHT, BISHOP, ROOK, QUEEN, KING, PIECE_NONE };

// Piece characters used in the mailbox board: uppercase = white, lowercase = black, '.' = empty
constexpr char EMPTY_SQ = '.';

inline int fileOf(Square s) { return s % 8; }
inline int rankOf(Square s) { return s / 8; }
inline Square makeSquare(int file, int rank) { return rank * 8 + file; }
inline bool onBoard(int file, int rank) { return file >= 0 && file < 8 && rank >= 0 && rank < 8; }

std::string squareToStr(Square s);
Square strToSquare(const std::string &s);

enum MoveFlag {
    QUIET = 0,
    CAPTURE = 1,
    DOUBLE_PUSH = 2,
    KING_CASTLE = 3,
    QUEEN_CASTLE = 4,
    EN_PASSANT = 5,
    PROMO_N = 6,
    PROMO_B = 7,
    PROMO_R = 8,
    PROMO_Q = 9,
    PROMO_N_CAPTURE = 10,
    PROMO_B_CAPTURE = 11,
    PROMO_R_CAPTURE = 12,
    PROMO_Q_CAPTURE = 13,
};

struct Move {
    Square from = NO_SQUARE;
    Square to = NO_SQUARE;
    MoveFlag flag = QUIET;

    bool isCapture() const {
        return flag == CAPTURE || flag == EN_PASSANT ||
               (flag >= PROMO_N_CAPTURE && flag <= PROMO_Q_CAPTURE);
    }
    bool isPromotion() const {
        return flag == PROMO_N || flag == PROMO_B || flag == PROMO_R || flag == PROMO_Q ||
               flag == PROMO_N_CAPTURE || flag == PROMO_B_CAPTURE || flag == PROMO_R_CAPTURE ||
               flag == PROMO_Q_CAPTURE;
    }
    bool isCastle() const { return flag == KING_CASTLE || flag == QUEEN_CASTLE; }

    PieceType promoType() const {
        switch (flag) {
            case PROMO_N: case PROMO_N_CAPTURE: return KNIGHT;
            case PROMO_B: case PROMO_B_CAPTURE: return BISHOP;
            case PROMO_R: case PROMO_R_CAPTURE: return ROOK;
            case PROMO_Q: case PROMO_Q_CAPTURE: return QUEEN;
            default: return PIECE_NONE;
        }
    }

    bool operator==(const Move &o) const {
        return from == o.from && to == o.to && flag == o.flag;
    }
};

std::string moveToUCI(const Move &m);
