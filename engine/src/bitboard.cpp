#include "bitboard.h"
#include <bit>
#include <cctype>
#include <iostream>
#include <sstream>
#include <utility>

namespace {
constexpr uint64_t FILE_A = 0x0101010101010101ULL;
constexpr uint64_t FILE_H = 0x8080808080808080ULL;
constexpr uint64_t RANK_3 = 0x0000000000FF0000ULL;
constexpr uint64_t RANK_6 = 0x0000FF0000000000ULL;

uint64_t squareBB(Square s) { return 1ULL << s; }

// Pops and returns the least-significant set bit's index (Square), clearing
// it from bb. The whole point of bitboard movegen: instead of looping over
// 64 squares and testing each, only ever visit squares that hold a piece.
Square popLSB(uint64_t &bb) {
    Square s = std::countr_zero(bb);
    bb &= bb - 1;
    return s;
}

using AttackTable = std::array<uint64_t, 64>;

AttackTable buildAttackTable(const std::vector<std::pair<int, int>> &offsets) {
    AttackTable table{};
    for (Square s = 0; s < 64; s++) {
        int file = fileOf(s), rank = rankOf(s);
        uint64_t bb = 0;
        for (auto &[df, dr] : offsets) {
            int nf = file + df, nr = rank + dr;
            if (onBoard(nf, nr)) bb |= squareBB(makeSquare(nf, nr));
        }
        table[s] = bb;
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

Piece pieceFromChar(char c) {
    Color color = std::isupper(static_cast<unsigned char>(c)) ? WHITE : BLACK;
    switch (std::toupper(static_cast<unsigned char>(c))) {
        case 'P': return makePiece(color, PAWN);
        case 'N': return makePiece(color, KNIGHT);
        case 'B': return makePiece(color, BISHOP);
        case 'R': return makePiece(color, ROOK);
        case 'Q': return makePiece(color, QUEEN);
        case 'K': return makePiece(color, KING);
        default: return NO_PIECE;
    }
}

char pieceToChar(Piece p) {
    static const char letters[12] = {'P', 'N', 'B', 'R', 'Q', 'K', 'p', 'n', 'b', 'r', 'q', 'k'};
    return letters[p];
}
}  // namespace

BitBoard::BitBoard() { setStartPos(); }

void BitBoard::setStartPos() {
    setFromFEN("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

void BitBoard::addPiece(Piece p, Square s) { pieces_[p] |= squareBB(s); }
void BitBoard::removePiece(Piece p, Square s) { pieces_[p] &= ~squareBB(s); }
void BitBoard::movePiece(Piece p, Square from, Square to) {
    pieces_[p] ^= squareBB(from) | squareBB(to);
}

void BitBoard::syncOccupancy() {
    occupancy_[WHITE] = 0;
    for (int p = WHITE_PAWN; p <= WHITE_KING; p++) occupancy_[WHITE] |= pieces_[p];
    occupancy_[BLACK] = 0;
    for (int p = BLACK_PAWN; p <= BLACK_KING; p++) occupancy_[BLACK] |= pieces_[p];
    allOccupancy_ = occupancy_[WHITE] | occupancy_[BLACK];
}

Piece BitBoard::pieceAt(Square s) const {
    uint64_t bb = squareBB(s);
    for (int p = 0; p < 12; p++) {
        if (pieces_[p] & bb) return static_cast<Piece>(p);
    }
    return NO_PIECE;
}

// Validates into a scratch buffer before touching member state -- same
// reasoning as Board::setFromFEN (see docs/LOG.md's Week 2 entry).
bool BitBoard::setFromFEN(const std::string &fen) {
    std::istringstream iss(fen);
    std::string boardPart, sideStr, castleStr, epStr;
    if (!(iss >> boardPart >> sideStr >> castleStr >> epStr)) return false;

    std::array<uint64_t, 12> newPieces{};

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
        } else {
            Piece p = pieceFromChar(c);
            if (p == NO_PIECE) return false;
            if (file >= 8 || rank < 0) return false;
            newPieces[p] |= squareBB(makeSquare(file, rank));
            file++;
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

    pieces_ = newPieces;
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

    syncOccupancy();
    return true;
}

std::string BitBoard::toFEN() const {
    std::ostringstream oss;
    for (int rank = 7; rank >= 0; rank--) {
        int emptyCount = 0;
        for (int file = 0; file < 8; file++) {
            Piece p = pieceAt(makeSquare(file, rank));
            if (p == NO_PIECE) {
                emptyCount++;
            } else {
                if (emptyCount > 0) {
                    oss << emptyCount;
                    emptyCount = 0;
                }
                oss << pieceToChar(p);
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

Square BitBoard::kingSquare(Color side) const {
    uint64_t bb = pieces_[makePiece(side, KING)];
    return bb ? std::countr_zero(bb) : NO_SQUARE;
}

bool BitBoard::isSquareAttacked(Square s, Color bySide) const {
    int file = fileOf(s), rank = rankOf(s);

    int pawnRankDelta = (bySide == WHITE) ? -1 : 1;
    for (int df : {-1, 1}) {
        int pf = file + df, pr = rank + pawnRankDelta;
        if (onBoard(pf, pr) &&
            (pieces_[makePiece(bySide, PAWN)] & squareBB(makeSquare(pf, pr)))) {
            return true;
        }
    }

    if (knightAttacks()[s] & pieces_[makePiece(bySide, KNIGHT)]) return true;
    if (kingAttacks()[s] & pieces_[makePiece(bySide, KING)]) return true;

    static const int diagDirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    static const int straightDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    uint64_t bishopsQueens = pieces_[makePiece(bySide, BISHOP)] | pieces_[makePiece(bySide, QUEEN)];
    uint64_t rooksQueens = pieces_[makePiece(bySide, ROOK)] | pieces_[makePiece(bySide, QUEEN)];

    for (auto &d : diagDirs) {
        int nf = file + d[0], nr = rank + d[1];
        while (onBoard(nf, nr)) {
            uint64_t bb = squareBB(makeSquare(nf, nr));
            if (allOccupancy_ & bb) {
                if (bishopsQueens & bb) return true;
                break;
            }
            nf += d[0];
            nr += d[1];
        }
    }
    for (auto &d : straightDirs) {
        int nf = file + d[0], nr = rank + d[1];
        while (onBoard(nf, nr)) {
            uint64_t bb = squareBB(makeSquare(nf, nr));
            if (allOccupancy_ & bb) {
                if (rooksQueens & bb) return true;
                break;
            }
            nf += d[0];
            nr += d[1];
        }
    }
    return false;
}

bool BitBoard::inCheck(Color side) const {
    Square k = kingSquare(side);
    if (k == NO_SQUARE) return false;
    return isSquareAttacked(k, side == WHITE ? BLACK : WHITE);
}

void BitBoard::genPawnMoves(Color side, std::vector<Move> &out) const {
    uint64_t pawns = pieces_[makePiece(side, PAWN)];
    uint64_t empty = ~allOccupancy_;
    uint64_t enemy = occupancy_[side == WHITE ? BLACK : WHITE];
    uint64_t epBB = (epSquare_ != NO_SQUARE) ? squareBB(epSquare_) : 0;

    auto addPawnMove = [&](Square from, Square to, bool isCap) {
        int toRank = rankOf(to);
        if (toRank == 0 || toRank == 7) {
            if (isCap) {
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
            out.push_back({from, to, isCap ? CAPTURE : QUIET});
        }
    };

    if (side == WHITE) {
        uint64_t singlePush = (pawns << 8) & empty;
        uint64_t doublePush = ((singlePush & RANK_3) << 8) & empty;
        uint64_t leftAttacks = (pawns & ~FILE_A) << 7;   // (file-1, rank+1)
        uint64_t rightAttacks = (pawns & ~FILE_H) << 9;  // (file+1, rank+1)

        uint64_t bb = singlePush;
        while (bb) { Square to = popLSB(bb); addPawnMove(to - 8, to, false); }
        bb = doublePush;
        while (bb) { Square to = popLSB(bb); out.push_back({to - 16, to, DOUBLE_PUSH}); }
        bb = leftAttacks & enemy;
        while (bb) { Square to = popLSB(bb); addPawnMove(to - 7, to, true); }
        bb = rightAttacks & enemy;
        while (bb) { Square to = popLSB(bb); addPawnMove(to - 9, to, true); }
        bb = leftAttacks & epBB;
        while (bb) { Square to = popLSB(bb); out.push_back({to - 7, to, EN_PASSANT}); }
        bb = rightAttacks & epBB;
        while (bb) { Square to = popLSB(bb); out.push_back({to - 9, to, EN_PASSANT}); }
    } else {
        uint64_t singlePush = (pawns >> 8) & empty;
        uint64_t doublePush = ((singlePush & RANK_6) >> 8) & empty;
        uint64_t leftAttacks = (pawns & ~FILE_A) >> 9;   // (file-1, rank-1)
        uint64_t rightAttacks = (pawns & ~FILE_H) >> 7;  // (file+1, rank-1)

        uint64_t bb = singlePush;
        while (bb) { Square to = popLSB(bb); addPawnMove(to + 8, to, false); }
        bb = doublePush;
        while (bb) { Square to = popLSB(bb); out.push_back({to + 16, to, DOUBLE_PUSH}); }
        bb = leftAttacks & enemy;
        while (bb) { Square to = popLSB(bb); addPawnMove(to + 9, to, true); }
        bb = rightAttacks & enemy;
        while (bb) { Square to = popLSB(bb); addPawnMove(to + 7, to, true); }
        bb = leftAttacks & epBB;
        while (bb) { Square to = popLSB(bb); out.push_back({to + 9, to, EN_PASSANT}); }
        bb = rightAttacks & epBB;
        while (bb) { Square to = popLSB(bb); out.push_back({to + 7, to, EN_PASSANT}); }
    }
}

void BitBoard::genKnightMoves(Color side, std::vector<Move> &out) const {
    uint64_t bb = pieces_[makePiece(side, KNIGHT)];
    uint64_t own = occupancy_[side];
    uint64_t enemy = occupancy_[side == WHITE ? BLACK : WHITE];
    while (bb) {
        Square s = popLSB(bb);
        uint64_t targets = knightAttacks()[s] & ~own;
        while (targets) {
            Square to = popLSB(targets);
            out.push_back({s, to, (squareBB(to) & enemy) ? CAPTURE : QUIET});
        }
    }
}

void BitBoard::genSlidingMoves(Color side, PieceType pt, std::vector<Move> &out) const {
    static const int diagDirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    static const int straightDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    uint64_t bb = pieces_[makePiece(side, pt)];
    uint64_t own = occupancy_[side];
    uint64_t enemy = occupancy_[side == WHITE ? BLACK : WHITE];

    while (bb) {
        Square s = popLSB(bb);
        int file = fileOf(s), rank = rankOf(s);

        auto scan = [&](const int dirs[4][2]) {
            for (int i = 0; i < 4; i++) {
                int nf = file + dirs[i][0], nr = rank + dirs[i][1];
                while (onBoard(nf, nr)) {
                    Square to = makeSquare(nf, nr);
                    uint64_t toBB = squareBB(to);
                    if (own & toBB) break;
                    if (enemy & toBB) {
                        out.push_back({s, to, CAPTURE});
                        break;
                    }
                    out.push_back({s, to, QUIET});
                    nf += dirs[i][0];
                    nr += dirs[i][1];
                }
            }
        };

        if (pt == BISHOP || pt == QUEEN) scan(diagDirs);
        if (pt == ROOK || pt == QUEEN) scan(straightDirs);
    }
}

void BitBoard::genKingMoves(Color side, std::vector<Move> &out) const {
    Square s = kingSquare(side);
    uint64_t own = occupancy_[side];
    uint64_t enemy = occupancy_[side == WHITE ? BLACK : WHITE];

    uint64_t targets = kingAttacks()[s] & ~own;
    while (targets) {
        Square to = popLSB(targets);
        out.push_back({s, to, (squareBB(to) & enemy) ? CAPTURE : QUIET});
    }

    Color opp = (side == WHITE) ? BLACK : WHITE;
    if (side == WHITE && s == makeSquare(4, 0)) {
        if ((castlingRights_ & WK_CASTLE) &&
            !(allOccupancy_ & (squareBB(makeSquare(5, 0)) | squareBB(makeSquare(6, 0)))) &&
            !isSquareAttacked(makeSquare(4, 0), opp) && !isSquareAttacked(makeSquare(5, 0), opp) &&
            !isSquareAttacked(makeSquare(6, 0), opp)) {
            out.push_back({s, makeSquare(6, 0), KING_CASTLE});
        }
        if ((castlingRights_ & WQ_CASTLE) &&
            !(allOccupancy_ & (squareBB(makeSquare(3, 0)) | squareBB(makeSquare(2, 0)) |
                                squareBB(makeSquare(1, 0)))) &&
            !isSquareAttacked(makeSquare(4, 0), opp) && !isSquareAttacked(makeSquare(3, 0), opp) &&
            !isSquareAttacked(makeSquare(2, 0), opp)) {
            out.push_back({s, makeSquare(2, 0), QUEEN_CASTLE});
        }
    } else if (side == BLACK && s == makeSquare(4, 7)) {
        if ((castlingRights_ & BK_CASTLE) &&
            !(allOccupancy_ & (squareBB(makeSquare(5, 7)) | squareBB(makeSquare(6, 7)))) &&
            !isSquareAttacked(makeSquare(4, 7), opp) && !isSquareAttacked(makeSquare(5, 7), opp) &&
            !isSquareAttacked(makeSquare(6, 7), opp)) {
            out.push_back({s, makeSquare(6, 7), KING_CASTLE});
        }
        if ((castlingRights_ & BQ_CASTLE) &&
            !(allOccupancy_ & (squareBB(makeSquare(3, 7)) | squareBB(makeSquare(2, 7)) |
                                squareBB(makeSquare(1, 7)))) &&
            !isSquareAttacked(makeSquare(4, 7), opp) && !isSquareAttacked(makeSquare(3, 7), opp) &&
            !isSquareAttacked(makeSquare(2, 7), opp)) {
            out.push_back({s, makeSquare(2, 7), QUEEN_CASTLE});
        }
    }
}

std::vector<Move> BitBoard::generatePseudoLegalMoves() const {
    std::vector<Move> moves;
    moves.reserve(48);
    Color side = sideToMove_;
    genPawnMoves(side, moves);
    genKnightMoves(side, moves);
    genSlidingMoves(side, BISHOP, moves);
    genSlidingMoves(side, ROOK, moves);
    genSlidingMoves(side, QUEEN, moves);
    genKingMoves(side, moves);
    return moves;
}

std::vector<Move> BitBoard::generateLegalMoves() {
    std::vector<Move> legal;
    Color side = sideToMove_;
    for (const Move &m : generatePseudoLegalMoves()) {
        makeMove(m);
        if (!inCheck(side)) legal.push_back(m);
        unmakeMove();
    }
    return legal;
}

void BitBoard::makeMove(const Move &m) {
    BBUndoInfo undo;
    undo.castlingRights = castlingRights_;
    undo.epSquare = epSquare_;
    undo.halfmoveClock = halfmoveClock_;
    undo.move = m;

    Color side = sideToMove_;
    Piece movingPiece = pieceAt(m.from());
    PieceType pt = typeOfPiece(movingPiece);

    Square newEp = NO_SQUARE;

    if (m.flag() == EN_PASSANT) {
        int capRank = (side == WHITE) ? rankOf(m.to()) - 1 : rankOf(m.to()) + 1;
        Square capSq = makeSquare(fileOf(m.to()), capRank);
        Piece capturedPawn = makePiece(side == WHITE ? BLACK : WHITE, PAWN);
        undo.captured = capturedPawn;
        removePiece(capturedPawn, capSq);
    } else if (m.isCapture()) {
        undo.captured = pieceAt(m.to());
        removePiece(undo.captured, m.to());
    }

    movePiece(movingPiece, m.from(), m.to());

    if (m.isPromotion()) {
        removePiece(movingPiece, m.to());
        addPiece(makePiece(side, m.promoType()), m.to());
    }

    if (m.flag() == DOUBLE_PUSH) {
        newEp = makeSquare(fileOf(m.from()), (rankOf(m.from()) + rankOf(m.to())) / 2);
    }

    if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
        int rank = rankOf(m.from());
        Square rookFrom = (m.flag() == KING_CASTLE) ? makeSquare(7, rank) : makeSquare(0, rank);
        Square rookTo = (m.flag() == KING_CASTLE) ? makeSquare(5, rank) : makeSquare(3, rank);
        movePiece(makePiece(side, ROOK), rookFrom, rookTo);
    }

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

    if (pt == PAWN || m.isCapture()) {
        halfmoveClock_ = 0;
    } else {
        halfmoveClock_++;
    }

    if (side == BLACK) fullmoveNumber_++;

    epSquare_ = newEp;
    sideToMove_ = (side == WHITE) ? BLACK : WHITE;

    syncOccupancy();
    history_.push_back(undo);
}

void BitBoard::unmakeMove() {
    BBUndoInfo undo = history_.back();
    history_.pop_back();
    const Move &m = undo.move;

    sideToMove_ = (sideToMove_ == WHITE) ? BLACK : WHITE;
    Color side = sideToMove_;

    if (side == BLACK) fullmoveNumber_--;

    Piece piece;
    if (m.isPromotion()) {
        removePiece(makePiece(side, m.promoType()), m.to());
        piece = makePiece(side, PAWN);
    } else {
        piece = pieceAt(m.to());
        removePiece(piece, m.to());
    }
    addPiece(piece, m.from());

    if (m.flag() == EN_PASSANT) {
        int capRank = (side == WHITE) ? rankOf(m.to()) - 1 : rankOf(m.to()) + 1;
        Square capSq = makeSquare(fileOf(m.to()), capRank);
        addPiece(undo.captured, capSq);
    } else if (undo.captured != NO_PIECE) {
        addPiece(undo.captured, m.to());
    }

    if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
        int rank = rankOf(m.from());
        Square rookFrom = (m.flag() == KING_CASTLE) ? makeSquare(7, rank) : makeSquare(0, rank);
        Square rookTo = (m.flag() == KING_CASTLE) ? makeSquare(5, rank) : makeSquare(3, rank);
        movePiece(makePiece(side, ROOK), rookTo, rookFrom);
    }

    castlingRights_ = undo.castlingRights;
    epSquare_ = undo.epSquare;
    halfmoveClock_ = undo.halfmoveClock;

    syncOccupancy();
}

void BitBoard::print() const {
    for (int rank = 7; rank >= 0; rank--) {
        std::cout << (rank + 1) << " ";
        for (int file = 0; file < 8; file++) {
            Piece p = pieceAt(makeSquare(file, rank));
            std::cout << (p == NO_PIECE ? '.' : pieceToChar(p)) << ' ';
        }
        std::cout << '\n';
    }
    std::cout << "  a b c d e f g h\n";
    std::cout << "FEN: " << toFEN() << "\n";
}
