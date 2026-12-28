#include "bitboard.h"
#include <algorithm>
#include <bit>
#include <cctype>
#include <iostream>
#include <sstream>
#include <utility>
#include "magic.h"
#include "zobrist.h"

namespace {
constexpr uint64_t FILE_A = 0x0101010101010101ULL;
constexpr uint64_t FILE_H = 0x8080808080808080ULL;
constexpr uint64_t RANK_3 = 0x0000000000FF0000ULL;
constexpr uint64_t RANK_6 = 0x0000FF0000000000ULL;

void ensureZobristInit() {
    static bool inited = false;
    if (!inited) {
        Zobrist::init();
        inited = true;
    }
}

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

// Every board mutation funnels through these three, so folding the Zobrist
// piece-key XOR in here (rather than at each makeMove/unmakeMove call site,
// the way Board does it) makes the incremental hash automatic everywhere --
// including inside promotion/castling/en-passant, which each call these
// more than once, without those call sites needing to know that.
void BitBoard::addPiece(Piece p, Square s) {
    pieces_[p] |= squareBB(s);
    zobristHash_ ^= Zobrist::pieceKeys[p][s];
    if (net_) NNUE::addPiece(*net_, accStack_.back(), p, s);
}
void BitBoard::removePiece(Piece p, Square s) {
    pieces_[p] &= ~squareBB(s);
    zobristHash_ ^= Zobrist::pieceKeys[p][s];
    if (net_) NNUE::removePiece(*net_, accStack_.back(), p, s);
}
void BitBoard::movePiece(Piece p, Square from, Square to) {
    pieces_[p] ^= squareBB(from) | squareBB(to);
    zobristHash_ ^= Zobrist::pieceKeys[p][from] ^ Zobrist::pieceKeys[p][to];
    if (net_) NNUE::movePiece(*net_, accStack_.back(), p, from, to);
}

void BitBoard::attachNet(const NNUE::Network *net) {
    net_ = net;
    accStack_.clear();
    if (net_) refreshAccumulator();
}

void BitBoard::refreshAccumulator() {
    accStack_.clear();
    accStack_.emplace_back();
    NNUE::refresh(*net_, *this, accStack_.back());
}

int BitBoard::evaluateNnue() const {
    return NNUE::toCentipawns(NNUE::forward(*net_, accStack_.back(), sideToMove_));
}

const NNUE::Accumulator &BitBoard::accumulator() const { return accStack_.back(); }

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

// Piece's enum values (WHITE_PAWN..BLACK_KING, 0..11) already match
// Zobrist::pieceKeys' indexing convention exactly -- no char conversion
// needed the way Board's version needs Zobrist::pieceIndex(char).
uint64_t BitBoard::computeZobristHash() const {
    uint64_t hash = 0;
    for (Square s = 0; s < 64; s++) {
        Piece p = pieceAt(s);
        if (p != NO_PIECE) hash ^= Zobrist::pieceKeys[p][s];
    }
    if (sideToMove_ == BLACK) hash ^= Zobrist::sideToMoveKey;
    for (int bit = 0; bit < 4; bit++) {
        if (castlingRights_ & (1 << bit)) hash ^= Zobrist::castleKeys[bit];
    }
    if (epSquare_ != NO_SQUARE) hash ^= Zobrist::epFileKeys[fileOf(epSquare_)];
    return hash;
}

// Validates into a scratch buffer before touching member state -- same
// reasoning as Board::setFromFEN (see docs/LOG.md's Week 2 entry).
bool BitBoard::setFromFEN(const std::string &fen) {
    ensureZobristInit();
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
    zobristHash_ = computeZobristHash();
    if (net_) refreshAccumulator();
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

    uint64_t bishopsQueens = pieces_[makePiece(bySide, BISHOP)] | pieces_[makePiece(bySide, QUEEN)];
    uint64_t rooksQueens = pieces_[makePiece(bySide, ROOK)] | pieces_[makePiece(bySide, QUEEN)];
    if (Magic::bishopAttacks(s, allOccupancy_) & bishopsQueens) return true;
    if (Magic::rookAttacks(s, allOccupancy_) & rooksQueens) return true;
    return false;
}

uint64_t BitBoard::knightAttacksFrom(Square s) { return knightAttacks()[s]; }

uint64_t BitBoard::attackersTo(Square s, uint64_t occupied) const {
    int file = fileOf(s), rank = rankOf(s);
    uint64_t attackers = 0;
    // A white pawn attacks s from one rank below it, a black pawn from
    // one rank above.
    for (int df : {-1, 1}) {
        if (onBoard(file + df, rank - 1))
            attackers |= pieces_[WHITE_PAWN] & squareBB(makeSquare(file + df, rank - 1));
        if (onBoard(file + df, rank + 1))
            attackers |= pieces_[BLACK_PAWN] & squareBB(makeSquare(file + df, rank + 1));
    }
    attackers |= knightAttacks()[s] & (pieces_[WHITE_KNIGHT] | pieces_[BLACK_KNIGHT]);
    attackers |= kingAttacks()[s] & (pieces_[WHITE_KING] | pieces_[BLACK_KING]);
    uint64_t queens = pieces_[WHITE_QUEEN] | pieces_[BLACK_QUEEN];
    attackers |= Magic::bishopAttacks(s, occupied) &
                 (pieces_[WHITE_BISHOP] | pieces_[BLACK_BISHOP] | queens);
    attackers |= Magic::rookAttacks(s, occupied) &
                 (pieces_[WHITE_ROOK] | pieces_[BLACK_ROOK] | queens);
    return attackers & occupied;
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
    uint64_t bb = pieces_[makePiece(side, pt)];
    uint64_t own = occupancy_[side];
    uint64_t enemy = occupancy_[side == WHITE ? BLACK : WHITE];

    while (bb) {
        Square s = popLSB(bb);

        uint64_t attacks = 0;
        if (pt == BISHOP || pt == QUEEN) attacks |= Magic::bishopAttacks(s, allOccupancy_);
        if (pt == ROOK || pt == QUEEN) attacks |= Magic::rookAttacks(s, allOccupancy_);
        attacks &= ~own;

        uint64_t targets = attacks;
        while (targets) {
            Square to = popLSB(targets);
            out.push_back({s, to, (squareBB(to) & enemy) ? CAPTURE : QUIET});
        }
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

// Week 8: legal moves via check/pin bitmasks instead of make/unmake+inCheck
// per pseudo-legal candidate. See DESIGN.md's "Pin and check masks" entry
// for the reasoning; this is the implementation.
std::vector<Move> BitBoard::generateLegalMoves() {
    Color side = sideToMove_;
    Color opp = (side == WHITE) ? BLACK : WHITE;
    Square king = kingSquare(side);

    uint64_t oppPawns = pieces_[makePiece(opp, PAWN)];
    uint64_t oppKnights = pieces_[makePiece(opp, KNIGHT)];
    uint64_t oppBishopsQueens = pieces_[makePiece(opp, BISHOP)] | pieces_[makePiece(opp, QUEEN)];
    uint64_t oppRooksQueens = pieces_[makePiece(opp, ROOK)] | pieces_[makePiece(opp, QUEEN)];

    // Checkers: every enemy piece currently attacking the king.
    uint64_t checkers = 0;
    {
        int file = fileOf(king), rank = rankOf(king);
        int pawnRankDelta = (opp == WHITE) ? -1 : 1;
        for (int df : {-1, 1}) {
            int pf = file + df, pr = rank + pawnRankDelta;
            if (onBoard(pf, pr)) {
                Square sq = makeSquare(pf, pr);
                if (oppPawns & squareBB(sq)) checkers |= squareBB(sq);
            }
        }
        checkers |= knightAttacks()[king] & oppKnights;
        checkers |= Magic::bishopAttacks(king, allOccupancy_) & oppBishopsQueens;
        checkers |= Magic::rookAttacks(king, allOccupancy_) & oppRooksQueens;
    }
    int numCheckers = std::popcount(checkers);

    // A non-king move is only legal if it lands on checkMask: capturing the
    // checker, or (for a sliding checker) interposing between it and the
    // king. Untouched (~0) when not in check; 0 in double check, since no
    // single non-king move can address two checkers at once.
    uint64_t checkMask = ~0ULL;
    if (numCheckers == 1) {
        Square checkerSq = std::countr_zero(checkers);
        PieceType cpt = typeOfPiece(pieceAt(checkerSq));
        if (cpt == ROOK || cpt == BISHOP || cpt == QUEEN) {
            bool viaRookRay =
                (cpt == ROOK) ||
                (cpt == QUEEN && (Magic::rookAttacks(king, allOccupancy_) & squareBB(checkerSq)));
            uint64_t rayFromKing = viaRookRay ? Magic::rookAttacks(king, allOccupancy_)
                                               : Magic::bishopAttacks(king, allOccupancy_);
            uint64_t rayFromChecker = viaRookRay ? Magic::rookAttacks(checkerSq, allOccupancy_)
                                                  : Magic::bishopAttacks(checkerSq, allOccupancy_);
            // Squares strictly between king and checker: the two rays only
            // share squares along the one line connecting them, the same
            // trick used below for pin rays.
            checkMask = (rayFromKing & rayFromChecker) | squareBB(checkerSq);
        } else {
            checkMask = squareBB(checkerSq);  // knight/pawn: capture only, can't block
        }
    } else if (numCheckers >= 2) {
        checkMask = 0;
    }

    // Pinned pieces: for each own piece that's the *nearest* blocker between
    // the king and an enemy slider along one of the 8 directions, check
    // whether removing it exposes that slider. If so, it's pinned, and can
    // only move along the ray connecting the king and the pinner (including
    // capturing the pinner).
    uint64_t pinned = 0;
    std::array<uint64_t, 64> pinRay{};
    auto findPins = [&](uint64_t oppSliders, bool isRook) {
        uint64_t rayFromKingFull = isRook ? Magic::rookAttacks(king, allOccupancy_)
                                           : Magic::bishopAttacks(king, allOccupancy_);
        uint64_t candidates = rayFromKingFull & occupancy_[side];
        while (candidates) {
            Square c = popLSB(candidates);
            uint64_t occWithoutC = allOccupancy_ & ~squareBB(c);
            uint64_t rayBeyond =
                isRook ? Magic::rookAttacks(king, occWithoutC) : Magic::bishopAttacks(king, occWithoutC);
            uint64_t pinnerBB = rayBeyond & oppSliders & ~rayFromKingFull;
            if (pinnerBB) {
                Square pinnerSq = std::countr_zero(pinnerBB);
                uint64_t rayFromPinner = isRook ? Magic::rookAttacks(pinnerSq, occWithoutC)
                                                 : Magic::bishopAttacks(pinnerSq, occWithoutC);
                pinned |= squareBB(c);
                pinRay[c] = (rayBeyond & rayFromPinner) | squareBB(pinnerSq);
            }
        }
    };
    findPins(oppRooksQueens, true);
    findPins(oppBishopsQueens, false);

    std::vector<Move> legal;
    legal.reserve(48);
    for (const Move &m : generatePseudoLegalMoves()) {
        if (m.from() == king) {
            if (m.isCastle()) {
                legal.push_back(m);  // genKingMoves already verified start/pass/land squares
                continue;
            }
            // A king can't "hide" behind the square it's leaving: a
            // slider's ray must be tested as if the king had already
            // vacated it, so remove it from occupancy for this check only.
            allOccupancy_ &= ~squareBB(king);
            bool safe = !isSquareAttacked(m.to(), opp);
            allOccupancy_ |= squareBB(king);
            if (safe) legal.push_back(m);
            continue;
        }

        if (numCheckers >= 2) continue;  // only king moves are legal in double check

        if (m.flag() == EN_PASSANT) {
            int capRank = (side == WHITE) ? rankOf(m.to()) - 1 : rankOf(m.to()) + 1;
            Square capSq = makeSquare(fileOf(m.to()), capRank);

            if (numCheckers == 1 && !((checkMask & squareBB(m.to())) || (checkers & squareBB(capSq)))) {
                continue;  // doesn't capture the checker or block the check
            }
            if ((pinned & squareBB(m.from())) && !(pinRay[m.from()] & squareBB(m.to()))) {
                continue;
            }
            // The classic "en passant pin": removing both pawns from the
            // same rank at once can expose the king along it, even though
            // neither pawn was individually pinned before the move. Not
            // caught by the per-piece pin check above, so simulate it
            // directly -- still O(1), just two magic lookups.
            uint64_t occ = allOccupancy_;
            occ &= ~squareBB(m.from());
            occ &= ~squareBB(capSq);
            occ |= squareBB(m.to());
            if ((Magic::rookAttacks(king, occ) & oppRooksQueens) ||
                (Magic::bishopAttacks(king, occ) & oppBishopsQueens)) {
                continue;
            }
            legal.push_back(m);
            continue;
        }

        uint64_t allowed = (numCheckers == 1) ? checkMask : ~0ULL;
        if (pinned & squareBB(m.from())) allowed &= pinRay[m.from()];
        if (allowed & squareBB(m.to())) legal.push_back(m);
    }
    return legal;
}

// The pre-Week-8 algorithm, kept for bitboard_differential_test.cpp only.
// See board.h/board.cpp's Board::generateLegalMoves for the mailbox
// equivalent this mirrors.
std::vector<Move> BitBoard::generateLegalMovesReference() {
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
    undo.zobristHash = zobristHash_;
    undo.move = m;

    // The new position's accumulator starts as a copy of this one; the
    // piece changes below update it (addPiece/removePiece/movePiece).
    if (net_) accStack_.push_back(accStack_.back());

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

    // King buckets (experiment 3): a king moving into another bucket
    // rebuilds its own side's half of the accumulator from the board; the
    // other half was updated incrementally like any piece.
    if constexpr (NNUE::kBuckets > 1) {
        if (net_ && pt == KING && NNUE::kingBucket(side, m.to()) != accStack_.back().bucket[side])
            NNUE::refreshPerspective(*net_, *this, accStack_.back(), side);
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

    for (int bit = 0; bit < 4; bit++) {
        int mask = 1 << bit;
        if ((undo.castlingRights & mask) != (castlingRights_ & mask)) {
            zobristHash_ ^= Zobrist::castleKeys[bit];
        }
    }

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

    syncOccupancy();
    history_.push_back(undo);
}

void BitBoard::makeNullMove() {
    BBUndoInfo undo;
    undo.castlingRights = castlingRights_;
    undo.epSquare = epSquare_;
    undo.halfmoveClock = halfmoveClock_;
    undo.zobristHash = zobristHash_;
    history_.push_back(undo);
    // No piece moves: the accumulator stays as it is (forward() takes the
    // side to move), so nothing is pushed here or popped in the unmake.

    if (epSquare_ != NO_SQUARE) zobristHash_ ^= Zobrist::epFileKeys[fileOf(epSquare_)];
    epSquare_ = NO_SQUARE;
    sideToMove_ = (sideToMove_ == WHITE) ? BLACK : WHITE;
    zobristHash_ ^= Zobrist::sideToMoveKey;
    // A pass is an irreversible boundary for repetition detection: no scan
    // reaches across it (DESIGN.md, repetition). Restored by the unmake.
    halfmoveClock_ = 0;
}

void BitBoard::unmakeNullMove() {
    const BBUndoInfo &undo = history_.back();
    sideToMove_ = (sideToMove_ == WHITE) ? BLACK : WHITE;
    epSquare_ = undo.epSquare;
    halfmoveClock_ = undo.halfmoveClock;
    zobristHash_ = undo.zobristHash;
    history_.pop_back();
}

bool BitBoard::isInsufficientMaterial() const {
    // Any pawn, rook or queen can still mate (or promote to something that can).
    const uint64_t heavy = pieces_[WHITE_PAWN] | pieces_[BLACK_PAWN] | pieces_[WHITE_ROOK] |
                           pieces_[BLACK_ROOK] | pieces_[WHITE_QUEEN] | pieces_[BLACK_QUEEN];
    if (heavy) return false;
    const uint64_t wn = pieces_[WHITE_KNIGHT], bn = pieces_[BLACK_KNIGHT];
    const uint64_t wb = pieces_[WHITE_BISHOP], bb = pieces_[BLACK_BISHOP];
    const int minors = __builtin_popcountll(wn | bn | wb | bb);
    if (minors <= 1) return true;  // K vs K, K+B vs K, K+N vs K
    // K+B vs K+B, both bishops on the same colour; no knights.
    if (minors == 2 && !(wn | bn) && __builtin_popcountll(wb) == 1 && __builtin_popcountll(bb) == 1) {
        constexpr uint64_t kDarkSquares = 0xAA55AA55AA55AA55ULL;
        return ((wb & kDarkSquares) != 0) == ((bb & kDarkSquares) != 0);
    }
    return false;
}

bool BitBoard::isRepetition() const {
    // history_[n - k] holds the hash of the position k plies ago. Same side
    // to move means even k; nothing older than the halfmove clock can recur.
    const int n = static_cast<int>(history_.size());
    for (int back = 2; back <= halfmoveClock_ && back <= n; back += 2) {
        if (history_[n - back].zobristHash == zobristHash_) return true;
    }
    return false;
}

namespace {
// The position's hash with the en-passant square left out unless an
// en-passant capture is legal (FIDE: such a square doesn't make the
// position different).
uint64_t repetitionKey(BitBoard &b) {
    const uint64_t h = b.hash();
    if (b.epSquare() == NO_SQUARE) return h;
    for (const Move &m : b.generateLegalMoves()) {
        if (m.flag() == EN_PASSANT) return h;
    }
    return h ^ Zobrist::epFileKeys[fileOf(b.epSquare())];
}
}  // namespace

int BitBoard::repetitionCount() const {
    // Walk back through the game on a copy, as far as the halfmove clock
    // allows (nothing older can recur), comparing every second position
    // (same side to move).
    BitBoard b = *this;
    const uint64_t key = repetitionKey(b);
    const int plies = std::min(halfmoveClock_, static_cast<int>(history_.size()));
    int count = 0;
    for (int back = 1; back <= plies; back++) {
        b.unmakeMove();
        if (back % 2 == 0 && repetitionKey(b) == key) count++;
    }
    return count;
}

void BitBoard::unmakeMove() {
    BBUndoInfo undo = history_.back();
    history_.pop_back();
    // The previous accumulator is still on the stack: the piece changes
    // below run without the net, and the stack is popped at the end. Past
    // the position the net was attached in (repetitionCount() walks back
    // through the game) there is none, so it is refreshed instead.
    const NNUE::Network *net = std::exchange(net_, nullptr);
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
    // The addPiece/removePiece/movePiece calls above already toggled the
    // hash back toward its pre-move piece placement, but the side-to-move/
    // castling/ep XORs from makeMove are still sitting on top; overwriting
    // with the exact value captured before makeMove touched anything is
    // simpler than manually reversing each one (and is what Board does).
    zobristHash_ = undo.zobristHash;

    syncOccupancy();
    net_ = net;
    if (net_) {
        if (accStack_.size() > 1) accStack_.pop_back();
        else refreshAccumulator();
    }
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
