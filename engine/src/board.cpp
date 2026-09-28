#include "board.h"
#include <cctype>
#include <iostream>
#include <sstream>
#include <utility>
#include "zobrist.h"

namespace {
void ensureZobristInit() {
    static bool inited = false;
    if (!inited) {
        Zobrist::init();
        inited = true;
    }
}

// Precomputed per-square attack tables for knights and kings: which squares
// a piece on square `s` reaches, independent of what's currently on the
// board. Built once (function-local static, lazily on first use) instead of
// re-deriving the offsets and bounds-checking them on every call -- both
// genKnightMoves/genKingMoves and isSquareAttacked's knight/king checks
// share the same table rather than each having its own offset loop.
using AttackTable = std::array<std::vector<Square>, 64>;

AttackTable buildAttackTable(const std::vector<std::pair<int, int>> &offsets) {
    AttackTable table;
    for (Square s = 0; s < 64; s++) {
        int file = fileOf(s), rank = rankOf(s);
        for (auto &[df, dr] : offsets) {
            int nf = file + df, nr = rank + dr;
            if (onBoard(nf, nr)) table[s].push_back(makeSquare(nf, nr));
        }
    }
    return table;
}

const AttackTable &knightAttacks() {
    static const AttackTable table = buildAttackTable(
        {{1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2}});
    return table;
}

const AttackTable &kingAttacks() {
    static const AttackTable table = buildAttackTable(
        {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}});
    return table;
}
} // namespace

Board::Board() {
    setStartPos();
}

Color Board::colorOf(char piece) {
    if (piece == EMPTY_SQ) return COLOR_NONE;
    return std::isupper(static_cast<unsigned char>(piece)) ? WHITE : BLACK;
}

PieceType Board::typeOf(char piece) {
    switch (std::toupper(static_cast<unsigned char>(piece))) {
        case 'P': return PAWN;
        case 'N': return KNIGHT;
        case 'B': return BISHOP;
        case 'R': return ROOK;
        case 'Q': return QUEEN;
        case 'K': return KING;
        default: return PIECE_NONE;
    }
}

bool Board::isFriendly(char piece, Color side) const {
    return piece != EMPTY_SQ && colorOf(piece) == side;
}

void Board::setStartPos() {
    setFromFEN("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

uint64_t Board::computeZobristHash() const {
    uint64_t hash = 0;
    for (Square s = 0; s < 64; s++) {
        char p = squares_[s];
        if (p != EMPTY_SQ) hash ^= Zobrist::pieceKeys[Zobrist::pieceIndex(p)][s];
    }
    if (sideToMove_ == BLACK) hash ^= Zobrist::sideToMoveKey;
    for (int bit = 0; bit < 4; bit++) {
        if (castlingRights_ & (1 << bit)) hash ^= Zobrist::castleKeys[bit];
    }
    if (epSquare_ != NO_SQUARE) hash ^= Zobrist::epFileKeys[fileOf(epSquare_)];
    return hash;
}

// Validates the whole FEN into a scratch buffer before touching any member
// state, so a malformed FEN returns false with the board left exactly as it
// was -- never partially overwritten.
bool Board::setFromFEN(const std::string &fen) {
    ensureZobristInit();

    std::istringstream iss(fen);
    std::string boardPart, sideStr, castleStr, epStr;
    if (!(iss >> boardPart >> sideStr >> castleStr >> epStr)) return false;

    std::array<char, 64> newSquares;
    newSquares.fill(EMPTY_SQ);

    int rank = 7, file = 0, ranksSeen = 1;
    for (char c : boardPart) {
        if (c == '/') {
            if (file != 8) return false;
            rank--;
            file = 0;
            ranksSeen++;
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            int n = c - '0';
            if (n < 1 || n > 8) return false;
            file += n;
            if (file > 8) return false;
        } else if (typeOf(c) != PIECE_NONE) {
            if (file >= 8 || rank < 0) return false;
            newSquares[makeSquare(file, rank)] = c;
            file++;
        } else {
            return false; // unrecognized character
        }
    }
    if (ranksSeen != 8 || file != 8) return false;

    if (sideStr != "w" && sideStr != "b") return false;

    if (castleStr.empty() || castleStr.find_first_not_of("KQkq-") != std::string::npos) {
        return false;
    }

    Square ep = strToSquare(epStr);
    if (epStr != "-" && ep == NO_SQUARE) return false;
    if (ep != NO_SQUARE && rankOf(ep) != 2 && rankOf(ep) != 5) return false;

    int halfmove = 0, fullmove = 1;
    iss >> halfmove >> fullmove;
    if (halfmove < 0 || fullmove < 1) return false;

    // Every field checked out -- commit.
    squares_ = newSquares;
    history_.clear();
    sideToMove_ = (sideStr == "w") ? WHITE : BLACK;

    castlingRights_ = 0;
    if (castleStr.find('K') != std::string::npos) castlingRights_ |= WK_CASTLE;
    if (castleStr.find('Q') != std::string::npos) castlingRights_ |= WQ_CASTLE;
    if (castleStr.find('k') != std::string::npos) castlingRights_ |= BK_CASTLE;
    if (castleStr.find('q') != std::string::npos) castlingRights_ |= BQ_CASTLE;

    epSquare_ = ep;
    halfmoveClock_ = halfmove;
    fullmoveNumber_ = fullmove;
    zobristHash_ = computeZobristHash();
    return true;
}

std::string Board::toFEN() const {
    std::ostringstream oss;
    for (int rank = 7; rank >= 0; rank--) {
        int emptyCount = 0;
        for (int file = 0; file < 8; file++) {
            char p = squares_[makeSquare(file, rank)];
            if (p == EMPTY_SQ) {
                emptyCount++;
            } else {
                if (emptyCount > 0) {
                    oss << emptyCount;
                    emptyCount = 0;
                }
                oss << p;
            }
        }
        if (emptyCount > 0) oss << emptyCount;
        if (rank > 0) oss << '/';
    }

    oss << ' ' << (sideToMove_ == WHITE ? 'w' : 'b') << ' ';

    std::string castle;
    if (castlingRights_ & WK_CASTLE) castle += 'K';
    if (castlingRights_ & WQ_CASTLE) castle += 'Q';
    if (castlingRights_ & BK_CASTLE) castle += 'k';
    if (castlingRights_ & BQ_CASTLE) castle += 'q';
    oss << (castle.empty() ? "-" : castle) << ' ';

    oss << squareToStr(epSquare_) << ' ' << halfmoveClock_ << ' ' << fullmoveNumber_;
    return oss.str();
}

Square Board::kingSquare(Color side) const {
    char target = (side == WHITE) ? 'K' : 'k';
    for (Square s = 0; s < 64; s++) {
        if (squares_[s] == target) return s;
    }
    return NO_SQUARE;
}

bool Board::isSquareAttacked(Square s, Color bySide) const {
    int file = fileOf(s), rank = rankOf(s);

    // Pawn attacks: a pawn of `bySide` attacks `s` if it sits one diagonal step
    // "behind" s from that pawn's perspective (i.e. the square the pawn would move from).
    int pawnRankDelta = (bySide == WHITE) ? -1 : 1;
    for (int df : {-1, 1}) {
        int pf = file + df, pr = rank + pawnRankDelta;
        if (onBoard(pf, pr)) {
            char p = squares_[makeSquare(pf, pr)];
            if (p != EMPTY_SQ && colorOf(p) == bySide && typeOf(p) == PAWN) return true;
        }
    }

    for (Square to : knightAttacks()[s]) {
        char p = squares_[to];
        if (p != EMPTY_SQ && colorOf(p) == bySide && typeOf(p) == KNIGHT) return true;
    }

    for (Square to : kingAttacks()[s]) {
        char p = squares_[to];
        if (p != EMPTY_SQ && colorOf(p) == bySide && typeOf(p) == KING) return true;
    }

    // Sliding attacks: bishop/queen on diagonals, rook/queen on files/ranks
    static const int diagDirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    static const int straightDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    for (auto &d : diagDirs) {
        int nf = file + d[0], nr = rank + d[1];
        while (onBoard(nf, nr)) {
            char p = squares_[makeSquare(nf, nr)];
            if (p != EMPTY_SQ) {
                if (colorOf(p) == bySide && (typeOf(p) == BISHOP || typeOf(p) == QUEEN)) return true;
                break;
            }
            nf += d[0];
            nr += d[1];
        }
    }

    for (auto &d : straightDirs) {
        int nf = file + d[0], nr = rank + d[1];
        while (onBoard(nf, nr)) {
            char p = squares_[makeSquare(nf, nr)];
            if (p != EMPTY_SQ) {
                if (colorOf(p) == bySide && (typeOf(p) == ROOK || typeOf(p) == QUEEN)) return true;
                break;
            }
            nf += d[0];
            nr += d[1];
        }
    }

    return false;
}

bool Board::inCheck(Color side) const {
    Square k = kingSquare(side);
    if (k == NO_SQUARE) return false;
    return isSquareAttacked(k, side == WHITE ? BLACK : WHITE);
}

void Board::addPawnMove(Square from, Square to, bool isCapture, std::vector<Move> &out) const {
    int toRank = rankOf(to);
    bool promotes = (toRank == 0 || toRank == 7);
    if (promotes) {
        if (isCapture) {
            out.push_back({from, to, PROMO_Q_CAPTURE});
            out.push_back({from, to, PROMO_R_CAPTURE});
            out.push_back({from, to, PROMO_B_CAPTURE});
            out.push_back({from, to, PROMO_N_CAPTURE});
        } else {
            out.push_back({from, to, PROMO_Q});
            out.push_back({from, to, PROMO_R});
            out.push_back({from, to, PROMO_B});
            out.push_back({from, to, PROMO_N});
        }
    } else {
        out.push_back({from, to, isCapture ? CAPTURE : QUIET});
    }
}

void Board::genPawnMoves(Square s, std::vector<Move> &out) const {
    Color side = colorOf(squares_[s]);
    int file = fileOf(s), rank = rankOf(s);
    int dir = (side == WHITE) ? 1 : -1;
    int startRank = (side == WHITE) ? 1 : 6;

    // Single push
    int r1 = rank + dir;
    if (onBoard(file, r1) && squares_[makeSquare(file, r1)] == EMPTY_SQ) {
        Square to = makeSquare(file, r1);
        addPawnMove(s, to, false, out);

        // Double push
        int r2 = rank + 2 * dir;
        if (rank == startRank && onBoard(file, r2) && squares_[makeSquare(file, r2)] == EMPTY_SQ) {
            out.push_back({s, makeSquare(file, r2), DOUBLE_PUSH});
        }
    }

    // Captures
    for (int df : {-1, 1}) {
        int cf = file + df, cr = rank + dir;
        if (!onBoard(cf, cr)) continue;
        Square to = makeSquare(cf, cr);
        char target = squares_[to];
        if (target != EMPTY_SQ && colorOf(target) != side) {
            addPawnMove(s, to, true, out);
        } else if (to == epSquare_ && epSquare_ != NO_SQUARE) {
            out.push_back({s, to, EN_PASSANT});
        }
    }
}

void Board::genKnightMoves(Square s, std::vector<Move> &out) const {
    Color side = colorOf(squares_[s]);
    for (Square to : knightAttacks()[s]) {
        char target = squares_[to];
        if (target == EMPTY_SQ) {
            out.push_back({s, to, QUIET});
        } else if (colorOf(target) != side) {
            out.push_back({s, to, CAPTURE});
        }
    }
}

void Board::genSlidingMoves(Square s, PieceType pt, std::vector<Move> &out) const {
    Color side = colorOf(squares_[s]);
    int file = fileOf(s), rank = rankOf(s);

    static const int diagDirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    static const int straightDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    auto scan = [&](const int dirs[4][2]) {
        for (int i = 0; i < 4; i++) {
            int nf = file + dirs[i][0], nr = rank + dirs[i][1];
            while (onBoard(nf, nr)) {
                Square to = makeSquare(nf, nr);
                char target = squares_[to];
                if (target == EMPTY_SQ) {
                    out.push_back({s, to, QUIET});
                } else {
                    if (colorOf(target) != side) out.push_back({s, to, CAPTURE});
                    break;
                }
                nf += dirs[i][0];
                nr += dirs[i][1];
            }
        }
    };

    if (pt == BISHOP || pt == QUEEN) scan(diagDirs);
    if (pt == ROOK || pt == QUEEN) scan(straightDirs);
}

void Board::genKingMoves(Square s, std::vector<Move> &out) const {
    Color side = colorOf(squares_[s]);

    for (Square to : kingAttacks()[s]) {
        char target = squares_[to];
        if (target == EMPTY_SQ) {
            out.push_back({s, to, QUIET});
        } else if (colorOf(target) != side) {
            out.push_back({s, to, CAPTURE});
        }
    }

    // Castling
    Color opp = (side == WHITE) ? BLACK : WHITE;
    if (side == WHITE && s == makeSquare(4, 0)) {
        if ((castlingRights_ & WK_CASTLE) &&
            squares_[makeSquare(5, 0)] == EMPTY_SQ && squares_[makeSquare(6, 0)] == EMPTY_SQ &&
            !isSquareAttacked(makeSquare(4, 0), opp) &&
            !isSquareAttacked(makeSquare(5, 0), opp) &&
            !isSquareAttacked(makeSquare(6, 0), opp)) {
            out.push_back({s, makeSquare(6, 0), KING_CASTLE});
        }
        if ((castlingRights_ & WQ_CASTLE) &&
            squares_[makeSquare(3, 0)] == EMPTY_SQ && squares_[makeSquare(2, 0)] == EMPTY_SQ &&
            squares_[makeSquare(1, 0)] == EMPTY_SQ &&
            !isSquareAttacked(makeSquare(4, 0), opp) &&
            !isSquareAttacked(makeSquare(3, 0), opp) &&
            !isSquareAttacked(makeSquare(2, 0), opp)) {
            out.push_back({s, makeSquare(2, 0), QUEEN_CASTLE});
        }
    } else if (side == BLACK && s == makeSquare(4, 7)) {
        if ((castlingRights_ & BK_CASTLE) &&
            squares_[makeSquare(5, 7)] == EMPTY_SQ && squares_[makeSquare(6, 7)] == EMPTY_SQ &&
            !isSquareAttacked(makeSquare(4, 7), opp) &&
            !isSquareAttacked(makeSquare(5, 7), opp) &&
            !isSquareAttacked(makeSquare(6, 7), opp)) {
            out.push_back({s, makeSquare(6, 7), KING_CASTLE});
        }
        if ((castlingRights_ & BQ_CASTLE) &&
            squares_[makeSquare(3, 7)] == EMPTY_SQ && squares_[makeSquare(2, 7)] == EMPTY_SQ &&
            squares_[makeSquare(1, 7)] == EMPTY_SQ &&
            !isSquareAttacked(makeSquare(4, 7), opp) &&
            !isSquareAttacked(makeSquare(3, 7), opp) &&
            !isSquareAttacked(makeSquare(2, 7), opp)) {
            out.push_back({s, makeSquare(2, 7), QUEEN_CASTLE});
        }
    }
}

std::vector<Move> Board::generatePseudoLegalMoves() const {
    std::vector<Move> moves;
    moves.reserve(48);
    for (Square s = 0; s < 64; s++) {
        char p = squares_[s];
        if (p == EMPTY_SQ || colorOf(p) != sideToMove_) continue;
        switch (typeOf(p)) {
            case PAWN: genPawnMoves(s, moves); break;
            case KNIGHT: genKnightMoves(s, moves); break;
            case BISHOP: genSlidingMoves(s, BISHOP, moves); break;
            case ROOK: genSlidingMoves(s, ROOK, moves); break;
            case QUEEN: genSlidingMoves(s, QUEEN, moves); break;
            case KING: genKingMoves(s, moves); break;
            default: break;
        }
    }
    return moves;
}

std::vector<Move> Board::generateLegalMoves() {
    std::vector<Move> legal;
    Color side = sideToMove_;
    for (const Move &m : generatePseudoLegalMoves()) {
        makeMove(m);
        if (!inCheck(side)) legal.push_back(m);
        unmakeMove();
    }
    return legal;
}

void Board::makeMove(const Move &m) {
    UndoInfo undo;
    undo.captured = squares_[m.to()];
    undo.castlingRights = castlingRights_;
    undo.epSquare = epSquare_;
    undo.halfmoveClock = halfmoveClock_;
    undo.zobristHash = zobristHash_;
    undo.move = m;

    char piece = squares_[m.from()];
    PieceType pt = typeOf(piece);
    Color side = colorOf(piece);

    Square newEp = NO_SQUARE;

    zobristHash_ ^= Zobrist::pieceKeys[Zobrist::pieceIndex(piece)][m.from()];

    if (m.flag() == EN_PASSANT) {
        int capRank = (side == WHITE) ? rankOf(m.to()) - 1 : rankOf(m.to()) + 1;
        Square capSq = makeSquare(fileOf(m.to()), capRank);
        undo.captured = squares_[capSq];
        zobristHash_ ^= Zobrist::pieceKeys[Zobrist::pieceIndex(undo.captured)][capSq];
        squares_[capSq] = EMPTY_SQ;
    } else if (undo.captured != EMPTY_SQ) {
        zobristHash_ ^= Zobrist::pieceKeys[Zobrist::pieceIndex(undo.captured)][m.to()];
    }

    squares_[m.to()] = piece;
    squares_[m.from()] = EMPTY_SQ;

    if (m.isPromotion()) {
        char promo;
        switch (m.promoType()) {
            case KNIGHT: promo = 'N'; break;
            case BISHOP: promo = 'B'; break;
            case ROOK: promo = 'R'; break;
            default: promo = 'Q'; break;
        }
        squares_[m.to()] = (side == WHITE) ? promo : std::tolower(promo);
    }

    zobristHash_ ^= Zobrist::pieceKeys[Zobrist::pieceIndex(squares_[m.to()])][m.to()];

    if (m.flag() == DOUBLE_PUSH) {
        newEp = makeSquare(fileOf(m.from()), (rankOf(m.from()) + rankOf(m.to())) / 2);
    }

    if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
        int rank = rankOf(m.from());
        Square rookFrom = (m.flag() == KING_CASTLE) ? makeSquare(7, rank) : makeSquare(0, rank);
        Square rookTo = (m.flag() == KING_CASTLE) ? makeSquare(5, rank) : makeSquare(3, rank);
        char rook = squares_[rookFrom];
        squares_[rookTo] = rook;
        squares_[rookFrom] = EMPTY_SQ;
        zobristHash_ ^= Zobrist::pieceKeys[Zobrist::pieceIndex(rook)][rookFrom];
        zobristHash_ ^= Zobrist::pieceKeys[Zobrist::pieceIndex(rook)][rookTo];
    }

    // Update castling rights
    if (pt == KING) {
        castlingRights_ &= (side == WHITE) ? ~(WK_CASTLE | WQ_CASTLE) : ~(BK_CASTLE | BQ_CASTLE);
    }
    auto clearRightsForSquare = [&](Square s) {
        if (s == makeSquare(0, 0)) castlingRights_ &= ~WQ_CASTLE;
        else if (s == makeSquare(7, 0)) castlingRights_ &= ~WK_CASTLE;
        else if (s == makeSquare(0, 7)) castlingRights_ &= ~BQ_CASTLE;
        else if (s == makeSquare(7, 7)) castlingRights_ &= ~BK_CASTLE;
    };
    clearRightsForSquare(m.from());
    clearRightsForSquare(m.to());

    for (int bit = 0; bit < 4; bit++) {
        int mask = 1 << bit;
        if ((undo.castlingRights & mask) != (castlingRights_ & mask)) {
            zobristHash_ ^= Zobrist::castleKeys[bit];
        }
    }

    // Halfmove clock: reset on pawn move or capture
    if (pt == PAWN || m.isCapture()) {
        halfmoveClock_ = 0;
    } else {
        halfmoveClock_++;
    }

    if (side == BLACK) fullmoveNumber_++;

    if (undo.epSquare != NO_SQUARE) zobristHash_ ^= Zobrist::epFileKeys[fileOf(undo.epSquare)];
    if (newEp != NO_SQUARE) zobristHash_ ^= Zobrist::epFileKeys[fileOf(newEp)];

    epSquare_ = newEp;
    sideToMove_ = (side == WHITE) ? BLACK : WHITE;
    zobristHash_ ^= Zobrist::sideToMoveKey;

    history_.push_back(undo);
}

void Board::unmakeMove() {
    UndoInfo undo = history_.back();
    history_.pop_back();
    const Move &m = undo.move;

    sideToMove_ = (sideToMove_ == WHITE) ? BLACK : WHITE;
    Color side = sideToMove_;

    if (side == BLACK) fullmoveNumber_--;

    char piece = squares_[m.to()];
    if (m.isPromotion()) {
        piece = (side == WHITE) ? 'P' : 'p';
    }

    squares_[m.from()] = piece;
    squares_[m.to()] = EMPTY_SQ;

    if (m.flag() == EN_PASSANT) {
        int capRank = (side == WHITE) ? rankOf(m.to()) - 1 : rankOf(m.to()) + 1;
        Square capSq = makeSquare(fileOf(m.to()), capRank);
        squares_[capSq] = undo.captured;
    } else if (undo.captured != EMPTY_SQ) {
        squares_[m.to()] = undo.captured;
    }

    if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
        int rank = rankOf(m.from());
        if (m.flag() == KING_CASTLE) {
            squares_[makeSquare(7, rank)] = squares_[makeSquare(5, rank)];
            squares_[makeSquare(5, rank)] = EMPTY_SQ;
        } else {
            squares_[makeSquare(0, rank)] = squares_[makeSquare(3, rank)];
            squares_[makeSquare(3, rank)] = EMPTY_SQ;
        }
    }

    castlingRights_ = undo.castlingRights;
    epSquare_ = undo.epSquare;
    halfmoveClock_ = undo.halfmoveClock;
    zobristHash_ = undo.zobristHash;
}

void Board::print() const {
    for (int rank = 7; rank >= 0; rank--) {
        std::cout << (rank + 1) << " ";
        for (int file = 0; file < 8; file++) {
            std::cout << squares_[makeSquare(file, rank)] << ' ';
        }
        std::cout << '\n';
    }
    std::cout << "  a b c d e f g h\n";
    std::cout << "FEN: " << toFEN() << "\n";
}
