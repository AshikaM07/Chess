#include "search.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <sstream>
#include "eval.h"
#include "see.h"

#ifdef PLY_STACK_PROBE
#include <pthread.h>
#include <cstdint>
#endif

namespace Search {
namespace {

// The static eval: the net's when one is attached to the board (the UCI
// option Eval nnue, DESIGN.md "NNUE in the search"), else the classic eval.
// Every eval in this file goes through here, the references' included.
int evaluate(const BitBoard &board) {
    return board.net() ? board.evaluateNnue() : Eval::evaluate(board);
}

#ifdef PLY_STACK_PROBE
// Debug builds of the Android app only (CMake option PLY_STACK_PROBE, DESIGN.md
// "The search thread's stack"): how much of the search thread's stack a search
// really used. Before the search, the thread's unused stack (below this frame,
// above the guard page) is filled with a pattern; after it, the lowest word no
// longer holding the pattern is the deepest the stack went.
namespace StackProbe {
constexpr std::uint64_t kPattern = 0x5A17C0DE5A17C0DEull;
thread_local int t_maxPly = 0;

struct Region {
    char *base = nullptr;  // lowest address of the stack (the guard is above it)
    char *top = nullptr;   // highest address
    std::size_t guard = 0;
    volatile std::uint64_t *lo = nullptr, *hi = nullptr;  // the painted words
    bool ok = false;
};

__attribute__((noinline)) Region paint() {
    Region r;
    t_maxPly = 0;
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return r;
    void *addr = nullptr;
    std::size_t size = 0, guard = 0;
    pthread_attr_getstack(&attr, &addr, &size);
    pthread_attr_getguardsize(&attr, &guard);
    pthread_attr_destroy(&attr);
    char here = 0;
    r.base = static_cast<char *>(addr);
    r.top = r.base + size;
    r.guard = guard;
    // 16 KB clear of the guard; 1 KB below this frame (its callees have
    // returned, and the loop below calls nothing). The first version left
    // 16 KB here, which hid any search using less than ~18.7 KB.
    char *from = r.base + guard + 16 * 1024;
    char *to = &here - 1024;
    if (to <= from) return r;
    r.lo = reinterpret_cast<volatile std::uint64_t *>((reinterpret_cast<std::uintptr_t>(from) + 7) & ~std::uintptr_t{7});
    r.hi = reinterpret_cast<volatile std::uint64_t *>(reinterpret_cast<std::uintptr_t>(to) & ~std::uintptr_t{7});
    for (volatile std::uint64_t *p = r.lo; p < r.hi; ++p) *p = kPattern;
    r.ok = true;
    return r;
}

// "info string stack size S used U headroom H think T maxply P" (bytes; T is
// how deep think()'s own frame sits, so (U - T) / P is the cost of one ply).
// "at-most": no painted word was touched, so U is only an upper bound.
std::string report(const Region &r, const char *thinkFrame) {
    if (!r.ok) return "info string stack probe unavailable\n";
    volatile std::uint64_t *p = r.lo;
    while (p < r.hi && *p == kPattern) ++p;
    const char *lowest = reinterpret_cast<const char *>(const_cast<std::uint64_t *>(p));
    std::ostringstream o;
    o << "info string stack size " << (r.top - r.base) << " guard " << r.guard << " used "
      << (r.top - lowest) << " headroom " << (lowest - (r.base + r.guard)) << " think "
      << (r.top - thinkFrame) << " maxply " << t_maxPly
      << (p == r.lo ? " reached-unpainted" : "") << (p == r.hi ? " at-most" : "") << "\n";
    return o.str();
}
}  // namespace StackProbe
#define PLY_PROBE_PLY(ply) \
    do { if ((ply) > StackProbe::t_maxPly) StackProbe::t_maxPly = (ply); } while (0)
#else
#define PLY_PROBE_PLY(ply) do {} while (0)
#endif

using Clock = std::chrono::steady_clock;

// Reset once per top-level call; a node counter cheap enough to check
// every node without a syscall, so the actual clock read (comparatively
// expensive) only happens every 1024 nodes.
uint64_t g_nodeCount = 0;

bool timeUp(Clock::time_point start, int budgetMs) {
    if (budgetMs <= 0) return false;
    auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    return elapsed >= budgetMs;
}

// Quiescence searches ply beyond this nowhere else to go but the static
// eval (mutual checks could otherwise extend it indefinitely). Same value
// as the killer table's size, so a quiescence node always has a slot.
constexpr int kMaxPly = 128;

// Moves quiescence searches when not in check: captures, and queen
// promotions (a pawn about to queen at the horizon is as much a blind
// spot as a hanging piece). See DESIGN.md's quiescence entry.
bool isQuiescenceMove(const Move &m) {
    return m.isCapture() || (m.isPromotion() && m.promoType() == QUEEN);
}

// Two reference quiescences, a chain of checks (see DESIGN.md's
// quiescence entry):
//
// quiescenceFullWidth() is the definition, literally: in check, the best
// of every legal move; otherwise the best of standing pat (the static
// eval) and every quiescence move. No pruning, no ordering. It enumerates
// every capture sequence to the end, which is exponential: on 37 of the
// 50 bench positions even a depth-0 search passes 5M nodes. (Memoizing
// each position's exact value was tried and finished just one more; the
// trees really are that big, not just transposed.) So a caller can cap it
// (negamaxReference's nodeLimit); past the cap it gives up, and the result
// is marked incomplete rather than wrong.
//
// quiescenceTextbook() is the same definition with textbook fail-hard
// alpha-beta: no fail-soft, and its own few lines of capture ordering,
// written separately from quiescence() below. Called with a full window
// it returns the exact value, cheaply enough to run on every bench
// position. Production quiescence is checked against it, and it against
// the full-width one wherever that finishes.
uint64_t g_refNodeLimit = 0;  // 0 = no limit
bool g_refAborted = false;

// `seePrune`: also skip captures with negative SEE when not in check -- the
// engine's rule, restated here so pruned quiescence has an oracle too.
int quiescenceTextbook(BitBoard &board, int ply, int alpha, int beta, bool seePrune) {
    ++g_nodeCount;
    std::vector<Move> moves = board.generateLegalMoves();
    bool inCheck = board.inCheck(board.sideToMove());
    if (moves.empty()) return inCheck ? -(MATE_SCORE - ply) : 0;
    if (ply >= kMaxPly) return evaluate(board);

    if (!inCheck) {
        int standPat = evaluate(board);
        if (standPat >= beta) return beta;
        if (standPat > alpha) alpha = standPat;
        std::erase_if(moves, [&](const Move &m) {
            if (!isQuiescenceMove(m)) return true;
            bool plainCapture = m.isCapture() && !m.isPromotion();
            return seePrune && plainCapture && see(board, m) < 0;
        });
    }
    // Biggest material gain first. Without any ordering, alpha-beta here is
    // barely better than full width (222M nodes for bench at depth 1).
    // Order can't change a full-window alpha-beta value, only its cost, and
    // this is deliberately its own few lines rather than mvvLvaScore().
    auto gain = [&](const Move &m) {
        static constexpr int kValue[] = {Eval::PAWN_VALUE, Eval::KNIGHT_VALUE, Eval::BISHOP_VALUE,
                                         Eval::ROOK_VALUE, Eval::QUEEN_VALUE, 0};
        int g = 0;
        if (m.flag() == EN_PASSANT) g += Eval::PAWN_VALUE;
        else if (m.isCapture()) g += kValue[typeOfPiece(board.pieceAt(m.to()))];
        if (m.isPromotion()) g += kValue[m.promoType()] - Eval::PAWN_VALUE;
        return g * 8 - typeOfPiece(board.pieceAt(m.from()));
    };
    std::stable_sort(moves.begin(), moves.end(),
                     [&](const Move &a, const Move &b) { return gain(a) > gain(b); });
    for (const Move &m : moves) {
        board.makeMove(m);
        int score = -quiescenceTextbook(board, ply + 1, -beta, -alpha, seePrune);
        board.unmakeMove();
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

int quiescenceFullWidth(BitBoard &board, int ply) {
    if (++g_nodeCount > g_refNodeLimit && g_refNodeLimit) {
        g_refAborted = true;
        return 0;
    }
    std::vector<Move> moves = board.generateLegalMoves();
    bool inCheck = board.inCheck(board.sideToMove());
    if (moves.empty()) return inCheck ? -(MATE_SCORE - ply) : 0;
    if (ply >= kMaxPly) return evaluate(board);

    int best = inCheck ? -INFINITY_SCORE : evaluate(board);
    for (const Move &m : moves) {
        if (!inCheck && !isQuiescenceMove(m)) continue;
        board.makeMove(m);
        best = std::max(best, -quiescenceFullWidth(board, ply + 1));
        board.unmakeMove();
    }
    return best;
}

// Weeks 1-2's search, as written then: full width, no pruning, no move
// ordering. It's the answer alphaBeta() below gets checked against, so it
// needs to stay simple enough to trust by inspection, the same reason
// Board (the mailbox array) never picked up bitboard-style optimizations
// either. The one change since: `leaves` picks what its leaves do -- the
// static eval as before, or one of the reference quiescences (Weeks 7-8).
int negamaxReferenceRec(BitBoard &board, int depth, int ply, std::vector<Move> &pv,
                         std::atomic<bool> &stop, Clock::time_point start, int budgetMs,
                         ReferenceLeaves leaves) {
    pv.clear();

    if ((++g_nodeCount & 0x3FF) == 0 &&
        (stop.load(std::memory_order_relaxed) || timeUp(start, budgetMs))) {
        stop.store(true, std::memory_order_relaxed);
        return 0;
    }

    std::vector<Move> moves = board.generateLegalMoves();
    if (moves.empty()) {
        // No legal moves: checkmate (as bad as possible, but prefer being
        // mated *later* -- ply counts up from the root, so subtracting it
        // makes a mate found deeper in the tree score better than an
        // immediate one) or stalemate (exactly a draw).
        return board.inCheck(board.sideToMove()) ? -(MATE_SCORE - ply) : 0;
    }
    if (depth == 0) {
        switch (leaves) {
            case ReferenceLeaves::STATIC_EVAL: return evaluate(board);
            case ReferenceLeaves::QUIESCENCE:
                return quiescenceTextbook(board, ply, -INFINITY_SCORE, INFINITY_SCORE, false);
            case ReferenceLeaves::QUIESCENCE_SEE:
                return quiescenceTextbook(board, ply, -INFINITY_SCORE, INFINITY_SCORE, true);
            case ReferenceLeaves::QUIESCENCE_FULL_WIDTH: return quiescenceFullWidth(board, ply);
        }
    }

    int best = -INFINITY_SCORE;
    std::vector<Move> childPv;
    for (const Move &m : moves) {
        board.makeMove(m);
        int score = -negamaxReferenceRec(board, depth - 1, ply + 1, childPv, stop, start,
                                         budgetMs, leaves);
        board.unmakeMove();

        if (stop.load(std::memory_order_relaxed)) {
            return best == -INFINITY_SCORE ? 0 : best;
        }
        if (score > best) {
            best = score;
            pv.clear();
            pv.push_back(m);
            pv.insert(pv.end(), childPv.begin(), childPv.end());
        }
    }
    return best;
}

// Everything alphaBetaRec needs besides the position and window, in one
// place so move-ordering state (and later killers/history) doesn't mean
// threading yet another parameter through every recursive call.
struct SearchContext {
    std::atomic<bool> *stop = nullptr;
    Clock::time_point start;
    int budgetMs = 0;
    // Abort once this many nodes are searched (checked every 1024 nodes,
    // with the time); 0 = no limit. Only searchNodes() sets it (datagen).
    uint64_t nodeLimit = 0;
    TranspositionTable *tt = nullptr;  // nullptr: search without one
    // Off only in tests that need the old leaf behavior (static eval).
    bool quiescence = true;
    // Skip negative-SEE captures in quiescence (Weeks 7-8 step 3). Off only
    // in tests comparing against unpruned quiescence.
    bool seePruning = true;
    uint64_t qnodes = 0;  // nodes searched by quiescence(), for bench
    // The previous iteration's principal variation. Without a hash table
    // it's the best available guess at "the move that was best here last
    // time" -- but only for nodes actually on that line.
    std::vector<Move> prevPv;
    // Killer moves: per ply, the last two *quiet* moves that caused a beta
    // cutoff there. A move that refuted one position at a given ply often
    // refutes its siblings too (the same threat, answered the same way).
    // Captures never go in: MVV-LVA already orders them, and storing one
    // would push a real quiet killer out of its slot. Cleared at the start
    // of each search (a stale killer from an unrelated position is worse
    // than none); kept across that search's own iterations, which all
    // describe the same position. A default Move (a1a1) can never match a
    // legal move, so empty slots are harmless.
    static constexpr int kMaxPly = Search::kMaxPly;
    std::array<std::array<Move, 2>, kMaxPly> killers{};
    // Move-ordering diagnostics, reported by `bench`. Cheap enough (a few
    // increments per cutoff) to leave on permanently.
    CutoffStats stats;
    // Owned by the caller (see History in search.h): the UCI loop keeps one
    // per game; bench and the tests pass a fresh one per search.
    History *history = nullptr;
    Features features;
    // MultiPV: root moves left out of this root search (the lines already
    // found at this depth). Empty in an ordinary search, which is then
    // exactly the search it always was.
    std::vector<Move> rootExclude;
};

bool isQuiet(const Move &m) { return !m.isCapture() && !m.isPromotion(); }
}  // namespace

void History::clear() {
    for (auto &side : table_)
        for (auto &from : side)
            for (int &v : from) v = 0;
}

void History::age() {
    for (auto &side : table_)
        for (auto &from : side)
            for (int &v : from) v /= 2;
}

void History::reward(Color side, const Move &m, int depth) {
    int &entry = table_[side][m.from()][m.to()];
    entry += depth * depth;
    // Halving everything (not just clamping this entry) keeps the relative
    // order of all the other entries intact.
    if (entry > kMax) age();
}

namespace {

void storeKiller(SearchContext &ctx, int ply, const Move &m) {
    if (ply >= SearchContext::kMaxPly || !isQuiet(m)) return;
    auto &slots = ctx.killers[ply];
    if (slots[0] == m) return;  // already the newest; don't let it evict the other slot
    slots[1] = slots[0];
    slots[0] = m;
}

// MVV-LVA: most valuable victim first, and among captures of the same
// victim, least valuable attacker first -- winning a queen with a pawn
// before winning it with a rook, and either before any quiet move. The
// victim rank is scaled by 10 so it always dominates the attacker rank
// (0-5). A queen promotion without a capture slots in just below capturing
// a queen. Quiet moves score 0.
int mvvLvaScore(const BitBoard &board, const Move &m) {
    int score = 0;
    if (m.isCapture()) {
        PieceType victim =
            m.flag() == EN_PASSANT ? PAWN : typeOfPiece(board.pieceAt(m.to()));
        PieceType attacker = typeOfPiece(board.pieceAt(m.from()));
        score = 1000 + (victim + 1) * 10 - attacker;
    }
    if (m.isPromotion() && m.promoType() == QUEEN) score += 1000 + 45;
    return score;
}

// Ordering tiers, each strictly above the next: captures and queen
// promotions (by MVV-LVA), then this ply's two killers, then every other
// quiet move by history score (0 to History::kMax). Underpromotions that
// aren't captures fall to 0: rarely the refutation, and not "quiet" for
// killer/history purposes either.
constexpr int kCaptureTier = 3'000'000;
constexpr int kKiller1 = 2'000'001;
constexpr int kKiller2 = 2'000'000;
static_assert(History::kMax < kKiller2, "history must stay below the killer tier");

// A killer only gets its bonus if it's quiet *here*: the same from/to could
// be a capture in this position, and then MVV-LVA already placed it.
int orderingScore(const BitBoard &board, const SearchContext &ctx, int ply, const Move &m) {
    int mvvLva = mvvLvaScore(board, m);
    if (mvvLva > 0) return kCaptureTier + mvvLva;
    if (!isQuiet(m)) return 0;
    if (ply < SearchContext::kMaxPly) {
        if (m == ctx.killers[ply][0]) return kKiller1;
        if (m == ctx.killers[ply][1]) return kKiller2;
    }
    return ctx.history->score(board.sideToMove(), m);
}

// Reorders moves[first..] by descending ordering score. stable_sort, so
// moves that tie keep their generation order -- the search stays
// deterministic, and each heuristic only changes the order of the moves it
// actually scores.
void orderMoves(const BitBoard &board, const SearchContext &ctx, int ply,
                std::vector<Move> &moves, size_t first) {
    if (moves.size() - first < 2) return;
    std::vector<std::pair<int, Move>> scored;
    scored.reserve(moves.size() - first);
    for (size_t i = first; i < moves.size(); i++) {
        scored.emplace_back(orderingScore(board, ctx, ply, moves[i]), moves[i]);
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto &a, const auto &b) { return a.first > b.first; });
    for (size_t i = 0; i < scored.size(); i++) moves[first + i] = scored[i].second;
}

// Quiescence search: what the main search does at depth 0 instead of
// trusting the static eval of a position with captures still pending
// (the horizon effect). Stand pat bounds it: the side to move can always
// decline to capture, so a capture only matters if it beats the static
// eval. In check there's no standing pat, so every evasion is searched.
// No TT here at all -- DESIGN.md explains why.
int quiescence(BitBoard &board, int ply, int alpha, int beta, SearchContext &ctx) {
    if ((++g_nodeCount & 0x3FF) == 0 &&
        (ctx.stop->load(std::memory_order_relaxed) || timeUp(ctx.start, ctx.budgetMs) ||
         (ctx.nodeLimit && g_nodeCount >= ctx.nodeLimit))) {
        ctx.stop->store(true, std::memory_order_relaxed);
        return 0;
    }
    ctx.qnodes++;
    PLY_PROBE_PLY(ply);

    std::vector<Move> moves = board.generateLegalMoves();
    bool inCheck = board.inCheck(board.sideToMove());
    if (moves.empty()) return inCheck ? -(MATE_SCORE - ply) : 0;
    if (ply >= kMaxPly) return evaluate(board);

    int best = -INFINITY_SCORE;
    if (!inCheck) {
        best = evaluate(board);  // stand pat
        if (best >= beta) return best;
        if (best > alpha) alpha = best;
        // Captures that lose material on their square (negative SEE) are
        // skipped; promotions never are. See DESIGN.md's SEE entry for why
        // this can change the result, not just the cost.
        std::erase_if(moves, [&](const Move &m) {
            return !isQuiescenceMove(m) || (ctx.seePruning && m.isCapture() &&
                                            !m.isPromotion() && see(board, m) < 0);
        });
    }
    orderMoves(board, ctx, ply, moves, 0);

    for (const Move &m : moves) {
        board.makeMove(m);
        int score = -quiescence(board, ply + 1, -beta, -alpha, ctx);
        board.unmakeMove();

        if (ctx.stop->load(std::memory_order_relaxed)) return 0;
        if (score > best) best = score;
        if (best > alpha) alpha = best;
        if (alpha >= beta) break;
    }
    return best;
}

// `onPv` is true only while every move from the root down to this node
// matches prevPv; once the search steps off that line, prevPv[ply] says
// nothing about this position and isn't used.
// The null-move guard against zugzwang: passing is only a fair test when
// the side to move has a piece, and so (almost always) a spare move that
// doesn't hurt. With only king and pawns, zugzwang is common.
bool hasNonPawnMaterial(const BitBoard &board, Color side) {
    return board.pieceBB(makePiece(side, KNIGHT)) | board.pieceBB(makePiece(side, BISHOP)) |
           board.pieceBB(makePiece(side, ROOK)) | board.pieceBB(makePiece(side, QUEEN));
}

// Late move reductions (see DESIGN.md): floor(0.75 + ln(depth) * ln(move
// number) / 2.25), indexed by remaining depth and 1-based move number,
// both capped at 63. Built once; the logs are too slow for every node.
const auto kLmrTable = [] {
    std::array<std::array<int, 64>, 64> t{};
    for (int d = 1; d < 64; d++)
        for (int n = 1; n < 64; n++)
            t[d][n] = static_cast<int>(0.75 + std::log(d) * std::log(n) / 2.25);
    return t;
}();

int lmrReduction(int depth, int moveNumber) {
    return kLmrTable[std::min(depth, 63)][std::min(moveNumber, 63)];
}

// `nullAllowed` is false only for the search directly under a null move,
// so two passes never happen in a row.
int alphaBetaRec(BitBoard &board, int depth, int ply, int alpha, int beta, std::vector<Move> &pv,
                  SearchContext &ctx, bool onPv, bool nullAllowed = true) {
    pv.clear();
    if (ply > ctx.stats.maxPly) ctx.stats.maxPly = ply;
    PLY_PROBE_PLY(ply);
    // A hard limit, as quiescence has: nothing else bounds a main-search
    // line (no repetition detection), and per-ply arrays stop here.
    if (ply >= kMaxPly) return evaluate(board);
    // Draws by rule (DESIGN.md, repetition). Never at the root, which must
    // return a move; before the TT, so a drawn node is neither probed nor
    // stored. At the fifty-move limit a checkmate still counts as mate.
    if (ctx.features.repetition && ply > 0) {
        if (board.isRepetition()) {
            ctx.stats.repetitionDraws++;
            return 0;
        }
        // No mate is possible in these material balances at all, so no
        // checkmate can take priority over this draw.
        if (board.isInsufficientMaterial()) {
            ctx.stats.insufficientMaterialDraws++;
            return 0;
        }
        if (board.halfmoveClock() >= 100) {
            if (board.inCheck(board.sideToMove()) && board.generateLegalMoves().empty()) {
                return -(MATE_SCORE - ply);
            }
            ctx.stats.fiftyMoveDraws++;
            return 0;
        }
    }
    if (depth == 0 && ctx.quiescence) return quiescence(board, ply, alpha, beta, ctx);

    if ((++g_nodeCount & 0x3FF) == 0 &&
        (ctx.stop->load(std::memory_order_relaxed) || timeUp(ctx.start, ctx.budgetMs) ||
         (ctx.nodeLimit && g_nodeCount >= ctx.nodeLimit))) {
        ctx.stop->store(true, std::memory_order_relaxed);
        return 0;
    }

    // Transposition table, before move generation so a usable hit skips
    // it too. Leaves (depth 0) neither probe nor store: evaluating is
    // cheaper than a probe that mostly misses. The root never returns
    // early from a hit, so it always ends up with a move to play.
    const int alphaOrig = alpha;
    Move hashMove;
    if (ctx.tt && depth > 0) {
        TTEntry e;
        if (ctx.tt->probe(board.hash(), ply, e)) {
            if (ply > 0 && e.depth >= depth &&
                (e.bound == Bound::EXACT || (e.bound == Bound::LOWER && e.score >= beta) ||
                 (e.bound == Bound::UPPER && e.score <= alpha))) {
                ctx.tt->stats.cutoffs++;
                return e.score;
            }
            hashMove = e.move;
        }
    }

    std::vector<Move> moves = board.generateLegalMoves();
    if (moves.empty()) {
        return board.inCheck(board.sideToMove()) ? -(MATE_SCORE - ply) : 0;
    }
    if (depth == 0) return evaluate(board);
    // MultiPV: the root skips the lines already found. think() never
    // excludes every legal move, so the root still has one to search.
    const bool restrictedRoot = ply == 0 && !ctx.rootExclude.empty();
    if (restrictedRoot) {
        moves.erase(std::remove_if(moves.begin(), moves.end(),
                                   [&](const Move &m) {
                                       return std::find(ctx.rootExclude.begin(),
                                                        ctx.rootExclude.end(),
                                                        m) != ctx.rootExclude.end();
                                   }),
                    moves.end());
    }

    // Null-move pruning (see DESIGN.md): pass, and if the opponent with a
    // free move still can't get below beta in a reduced search, fail high
    // without searching any real move. Only inside null windows, never in
    // check, never in a king-and-pawns position for the side passing.
    const bool inCheck = board.inCheck(board.sideToMove());
    // The static eval, for the pruning decisions below. Only they use it,
    // and they're all limited to null-window nodes off the root and out of
    // check, so it isn't computed anywhere else.
    const bool pruningNode = ply > 0 && beta - alpha == 1 && !inCheck;
    const int staticEval = pruningNode ? evaluate(board) : 0;

    // Reverse futility pruning (see DESIGN.md): this close to the leaves,
    // a position this far above beta isn't expected to come back below it
    // in the plies left. The bound returned is the eval minus the margin.
    // Never against a mate-score beta.
    if (ctx.features.reverseFutility && pruningNode && depth <= 5 &&
        std::abs(beta) < MATE_SCORE - MATE_PLY_THRESHOLD && staticEval - 80 * depth >= beta) {
        ctx.stats.rfpCutoffs++;
        return staticEval - 80 * depth;
    }

    // Never against a mate-score beta, as for reverse futility: a cutoff
    // there would return a mate bound found only after a pass (the clamp
    // below returns beta, which is then itself a mate score).
    if (ctx.features.nullMove && nullAllowed && pruningNode && depth >= 3 &&
        std::abs(beta) < MATE_SCORE - MATE_PLY_THRESHOLD &&
        hasNonPawnMaterial(board, board.sideToMove()) && staticEval >= beta) {
        const int R = depth > 6 ? 3 : 2;
        ctx.stats.nullMoveTries++;
        // Passing in check would let the opponent take the king; the
        // conditions above already exclude it. If they ever don't, the pass
        // is counted (a test asserts 0) and not made, rather than crashing.
        const bool passInCheck = board.inCheck(board.sideToMove());
        if (passInCheck) ctx.stats.nullTriedInCheck++;
        if (beta - alpha > 1) ctx.stats.nullTriedAtPv++;
        if (!hasNonPawnMaterial(board, board.sideToMove())) ctx.stats.nullTriedPawnsOnly++;
        if (board.lastMoveWasNull()) ctx.stats.nullTriedAfterNull++;
        if (R != (depth > 6 ? 3 : 2)) ctx.stats.nullWrongReduction++;
        if (!passInCheck) {
            std::vector<Move> nullPv;
            board.makeNullMove();
            int score = -alphaBetaRec(board, depth - 1 - R, ply + 1, -beta, -beta + 1, nullPv, ctx,
                                      false, false);
            board.unmakeNullMove();
            if (ctx.stop->load(std::memory_order_relaxed)) return 0;
            if (score >= beta) {
                ctx.stats.nullMoveCutoffs++;
                // A mate found after a pass can't actually be forced: don't
                // report or propagate it as one.
                const int value = score >= MATE_SCORE - MATE_PLY_THRESHOLD ? beta : score;
                if (std::abs(value) > MATE_SCORE - MATE_PLY_THRESHOLD)
                    ctx.stats.nullCutoffMateScore++;
                return value;
            }
        }
    }

    // First move: the previous iteration's PV move while on the PV, else
    // the hash move. At PV nodes these are nearly always the same move.
    bool pvMoveFound = false, hashMoveFirst = false;
    if (onPv && ply < static_cast<int>(ctx.prevPv.size())) {
        auto it = std::find(moves.begin(), moves.end(), ctx.prevPv[ply]);
        if (it != moves.end()) {
            std::rotate(moves.begin(), it, it + 1);
            pvMoveFound = true;
        }
    }
    if (!pvMoveFound && !(hashMove == Move{})) {
        auto it = std::find(moves.begin(), moves.end(), hashMove);
        if (it != moves.end()) {
            std::rotate(moves.begin(), it, it + 1);
            hashMoveFirst = true;
        } else {
            // With the full 64-bit key verified, the stored move is for this
            // exact position, so it can only be illegal if the key misses
            // part of the position (a Zobrist bug) or a genuine 64-bit
            // collision happened. Counted, not trusted: it's never played.
            ctx.tt->stats.hashMoveIllegal++;
        }
    }
    orderMoves(board, ctx, ply, moves, (pvMoveFound || hashMoveFirst) ? 1 : 0);

    auto isKillerHere = [&](const Move &mv) {
        return ply < SearchContext::kMaxPly && isQuiet(mv) &&
               (mv == ctx.killers[ply][0] || mv == ctx.killers[ply][1]);
    };

    // Futility pruning (see DESIGN.md): one or two plies from the
    // horizon, with the static eval so far below alpha that a quiet move
    // isn't expected to make up the difference, quiet moves that don't
    // give check are skipped. Never the first move searched.
    constexpr int kFutilityMargin[3] = {0, 150, 300};
    const bool futilityNode = ctx.features.futility && pruningNode && depth <= 2 &&
                              std::abs(alpha) < MATE_SCORE - MATE_PLY_THRESHOLD &&
                              staticEval + kFutilityMargin[depth] <= alpha;
    const int futilityValue = futilityNode ? staticEval + kFutilityMargin[depth] : 0;
    bool futilityPrunedAny = false;
    int movesSearched = 0;

    int best = -INFINITY_SCORE;
    std::vector<Move> childPv;
    int plainQuietsSearched = 0;  // non-killer quiet moves searched so far at this node
    for (size_t i = 0; i < moves.size(); i++) {
        const Move &m = moves[i];
        bool childOnPv = pvMoveFound && i == 0;
        board.makeMove(m);
        if (futilityNode && movesSearched > 0 && isQuiet(m) &&
            !board.inCheck(board.sideToMove())) {
            board.unmakeMove();
            ctx.stats.futilityPruned++;
            futilityPrunedAny = true;
            continue;
        }
        movesSearched++;
        auto searchChild = [&](int childDepth, int lo, int hi) {
            return -alphaBetaRec(board, childDepth, ply + 1, -hi, -lo, childPv, ctx, childOnPv);
        };
        auto stopped = [&] { return ctx.stop->load(std::memory_order_relaxed); };
        int score;
        if (i == 0) {
            score = searchChild(depth - 1, alpha, beta);
        } else {
            // PVS: a later move only has to be shown no better than alpha,
            // which a null window does more cheaply (see DESIGN.md). At a
            // node already in a null window, that's just the window.
            const int narrowBeta = ctx.features.pvs ? alpha + 1 : beta;
            // LMR: a late quiet move is first searched shallower. Never a
            // capture, promotion or killer, never in check or giving check;
            // the reduced depth stays at least 1. The check test is last:
            // it's the only condition that costs anything.
            int reduction = 0;
            if (ctx.features.lmr && depth >= 3 && i >= 3 && !inCheck && isQuiet(m) &&
                !isKillerHere(m) && !board.inCheck(board.sideToMove())) {
                reduction = std::min(lmrReduction(depth, static_cast<int>(i) + 1), depth - 2);
            }
            if (narrowBeta != beta) ctx.stats.nullWindowSearches++;
            if (reduction > 0) {
                ctx.stats.lmrReduced++;
                if (m.isCapture() || m.isPromotion()) ctx.stats.lmrReducedCapture++;
                if (ply < SearchContext::kMaxPly &&
                    (m == ctx.killers[ply][0] || m == ctx.killers[ply][1]))
                    ctx.stats.lmrReducedKiller++;
                if (board.inCheck(board.sideToMove())) ctx.stats.lmrReducedCheck++;
                if (inCheck) ctx.stats.lmrReducedInCheck++;
                if (i < 3) ctx.stats.lmrReducedEarly++;
                if (depth - 1 - reduction < 1) ctx.stats.lmrReducedTooDeep++;
                score = searchChild(depth - 1 - reduction, alpha, narrowBeta);
                const bool reducedBeatAlpha = score > alpha && !stopped();
                bool reSearched = false;
                // Beat alpha at reduced depth: it must agree at full depth
                // before it can count.
                if (score > alpha && !stopped()) {
                    ctx.stats.lmrReSearches++;
                    reSearched = true;
                    score = searchChild(depth - 1, alpha, narrowBeta);
                }
                if (reducedBeatAlpha && !reSearched) ctx.stats.lmrBeatAlphaNoReSearch++;
            } else {
                score = searchChild(depth - 1, alpha, narrowBeta);
            }
            // PVS: beat alpha without reaching beta -- its real value is
            // needed, so search it again with the full window.
            if (narrowBeta != beta && score > alpha && score < beta && !stopped()) {
                ctx.stats.reSearches++;
                score = searchChild(depth - 1, alpha, beta);
            }
        }
        board.unmakeMove();

        if (ctx.stop->load(std::memory_order_relaxed)) {
            return best == -INFINITY_SCORE ? 0 : best;
        }
        if (score > best) {
            best = score;
            pv.clear();
            pv.push_back(m);
            pv.insert(pv.end(), childPv.begin(), childPv.end());
        }
        if (best > alpha) alpha = best;
        if (alpha >= beta) {  // beta cutoff: the rest of this node's siblings can't matter
            bool byKiller = isKillerHere(m);
            auto record = [&](CutoffCounts &c) {
                c.cutoffs++;
                if (byKiller) c.byKiller++;
                if (hashMoveFirst) c.hashMoveFirst++;
                if (i == 0) {
                    c.firstMove++;
                    if (hashMoveFirst) c.byHashMove++;
                } else if (m.isCapture() || m.isPromotion()) {
                    c.lateCapture++;
                } else {
                    c.lateQuiet++;
                    if (plainQuietsSearched > 0) c.lateQuietAfterQuiet++;
                }
            };
            record(ctx.stats.all);
            if (depth >= 2) record(ctx.stats.interior);
            if (isQuiet(m)) {
                storeKiller(ctx, ply, m);
                // board has been unmade, so sideToMove() is the side that
                // played m.
                ctx.history->reward(board.sideToMove(), m, depth);
            }
            break;
        }
        if (isQuiet(m) && !isKillerHere(m)) plainQuietsSearched++;
    }
    // A skipped move could have scored up to eval + margin (still at most
    // alpha), so the node's fail-low bound can't be lower than that.
    if (futilityPrunedAny && best < futilityValue) best = futilityValue;

    // A restricted root's score is for some of its moves only: not the
    // position's value, so it isn't stored.
    if (ctx.tt && !restrictedRoot) {
        // Fail-soft: `best` is the exact value if it landed inside the
        // original window, otherwise a bound on it. A fail-low node's best
        // move is just the least-bad bound, so none is stored.
        Bound bound = best >= beta       ? Bound::LOWER
                      : best > alphaOrig ? Bound::EXACT
                                         : Bound::UPPER;
        Move move = bound == Bound::UPPER ? Move{} : pv.front();
        ctx.tt->store(board.hash(), depth, best, bound, move, ply);
    }
    return best;
}

// One iteration's root search (see DESIGN.md, aspiration windows). From
// depth 5, it starts with a window of +-25 around the previous iteration's
// score; a result on or outside the window is only a bound, so that side is
// widened (score -+ delta, delta doubling; past 500, or for a mate score,
// all the way to infinity) and the root searched again. Returns the score
// of the last search, which lands strictly inside its window unless the
// search was stopped. `pv` is that search's principal variation.
int searchRoot(BitBoard &board, int depth, int prevScore, std::vector<Move> &pv,
               SearchContext &ctx) {
    constexpr int kStartDepth = 5;
    constexpr int kInitialDelta = 25;
    constexpr int kMaxDelta = 500;
    auto isMate = [](int s) { return std::abs(s) > MATE_SCORE - MATE_PLY_THRESHOLD; };
    if (!ctx.features.aspiration || depth < kStartDepth || isMate(prevScore)) {
        return alphaBetaRec(board, depth, 0, -INFINITY_SCORE, INFINITY_SCORE, pv, ctx, true);
    }
    int delta = kInitialDelta;
    int alpha = prevScore - delta, beta = prevScore + delta;
    ctx.stats.aspirationSearches++;
    while (true) {
        int score = alphaBetaRec(board, depth, 0, alpha, beta, pv, ctx, true);
        if (ctx.stop->load(std::memory_order_relaxed)) return score;
        if (score <= alpha && alpha > -INFINITY_SCORE) {
            ctx.stats.aspirationFailLow++;
            alpha = (delta > kMaxDelta || isMate(score)) ? -INFINITY_SCORE : score - delta;
        } else if (score >= beta && beta < INFINITY_SCORE) {
            ctx.stats.aspirationFailHigh++;
            beta = (delta > kMaxDelta || isMate(score)) ? INFINITY_SCORE : score + delta;
        } else {
            return score;
        }
        delta *= 2;
    }
}

}  // namespace

// Week 14a (DESIGN.md, time management). The soft limit is the old budget
// without its fixed 50 ms subtraction (that's now the move overhead, taken
// off the hard limit, which is what actually has to finish in time); the
// hard limit is 3x the soft limit, never more than a quarter of what's
// left after the overhead. Below 1 s left, both are capped harder
// (time/20, time/8). Movetime is used as given, minus the overhead.
TimeBudget timeBudget(const Limits &limits, Color side) {
    const int overhead = std::max(limits.moveOverheadMs, 0);
    TimeBudget tb;
    if (limits.movetimeMs > 0) {
        tb.softMs = tb.hardMs = std::max(limits.movetimeMs - overhead, 1);
        return tb;
    }
    if (limits.infinite || limits.depth > 0) return tb;  // depth/explicit stop decide instead

    const int myTime = (side == WHITE) ? limits.wtimeMs : limits.btimeMs;
    const int myInc = (side == WHITE) ? limits.wincMs : limits.bincMs;
    if (myTime <= 0) return tb;

    const int usable = std::max(myTime - overhead, 1);
    const int base = limits.movesToGo > 0 ? myTime / (limits.movesToGo + 2) : myTime / 30;
    int soft = base + myInc / 2;
    int hard = std::min(3 * soft, usable / 4);
    if (myTime < 1000) {  // low-time floor: no long iteration takes the last of the clock
        soft = std::min(soft, myTime / 20);
        hard = std::min(hard, myTime / 8);
    }
    tb.hardMs = std::max(hard, 1);
    tb.softMs = std::clamp(soft, 1, tb.hardMs);
    return tb;
}

namespace {

// One whole line to stdout in a single write. The search thread's lines are
// built first and written at once: written piece by piece (<< by <<), a
// reply the main thread writes meanwhile (san, legalmoves: the web app asks
// for them during searches) could land inside the line ("bestmove san Nf3
// Nc6 Bb5" then "g1f3"), and the page lost both. Each << holds the stream's
// lock only for itself; one << of the whole line holds it for the line.
void writeLine(const std::string &line) {
    std::cout << line << std::flush;
}

std::string pvToString(const std::vector<Move> &pv) {
    std::string out;
    for (size_t i = 0; i < pv.size(); i++) {
        if (i) out += ' ';
        out += moveToUCI(pv[i]);
    }
    return out;
}

// UCI wants mate scores as "mate N" (moves to mate, signed: positive if
// the side to move delivers it, negative if they're the one getting
// mated) rather than the huge "cp" number they'd otherwise be -- some
// GUIs and tools misread a five-digit centipawn score as a real
// evaluation instead of recognizing it as a mate.
std::string scoreToUCI(int score) {
    int matePly = MATE_SCORE - std::abs(score);
    if (matePly > MATE_PLY_THRESHOLD) return "cp " + std::to_string(score);

    int movesToMate = (matePly + 1) / 2;  // e.g. matePly=1 (mate on this move) -> 1
    return "mate " + std::to_string(score > 0 ? movesToMate : -movesToMate);
}

}  // namespace

void think(BitBoard board, const Limits &limits, std::atomic<bool> &stop, TranspositionTable &tt,
           History &history) {
#ifdef PLY_STACK_PROBE
    char thinkFrame = 0;
    const StackProbe::Region probe = StackProbe::paint();
#endif
    auto start = Clock::now();
    const TimeBudget tb = timeBudget(limits, board.sideToMove());
    // The search itself aborts at the hard limit; the soft limit decides
    // between iterations.
    const int budgetMs = tb.hardMs;
    const int softMs = tb.softMs;
    int maxDepth = limits.depth > 0 ? limits.depth : 64;

    g_nodeCount = 0;
    std::vector<Move> bestPv;
    int bestScore = 0;

    SearchContext ctx;
    ctx.stop = &stop;
    ctx.start = start;
    ctx.budgetMs = budgetMs;
    ctx.tt = &tt;
    history.age();
    ctx.history = &history;
    const TTStats ttBefore = tt.stats;

    // MultiPV: never more lines than legal moves; 1 is the ordinary search.
    struct RootLine {
        int score;
        std::vector<Move> pv;
    };
    std::vector<RootLine> lines;
    const int multiLines =
        limits.multiPV > 1
            ? std::min(limits.multiPV, static_cast<int>(board.generateLegalMoves().size()))
            : 1;

    for (int depth = 1; depth <= maxDepth; depth++) {
        if (stop.load(std::memory_order_relaxed)) break;

        // Don't even attempt the next depth once more than half the
        // budget is already spent. Each ply typically costs several times
        // the previous one (branching factor), so starting past the
        // halfway point is very likely to blow well past the deadline
        // before the periodic in-search check catches it -- not barely
        // miss it. This is what actually prevents most timeouts; the
        // in-search check alone only bounds the overshoot of whichever
        // iteration is currently running, not whether starting it was a
        // good idea.
        if (softMs > 0 && depth > 1) {
            auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  Clock::now() - start)
                                  .count();
            if (elapsedMs > softMs / 2) break;
        }

        if (multiLines > 1) {
            // MultiPV: line i is the best move once lines 1..i-1 are left
            // out, each searched with last depth's line i as its guess.
            std::vector<RootLine> current;
            for (int i = 0; i < multiLines; i++) {
                const bool known = i < static_cast<int>(lines.size());
                std::vector<Move> pv;
                ctx.prevPv = known ? lines[i].pv : std::vector<Move>{};
                const int score =
                    searchRoot(board, depth, known ? lines[i].score : 0, pv, ctx);
                if (stop.load(std::memory_order_relaxed) || pv.empty()) break;
                current.push_back({score, pv});
                ctx.rootExclude.push_back(pv.front());
            }
            ctx.rootExclude.clear();
            // As below: a depth stopped partway keeps the last complete one.
            if (stop.load(std::memory_order_relaxed) ||
                static_cast<int>(current.size()) < multiLines)
                break;
            std::stable_sort(current.begin(), current.end(),
                             [](const RootLine &a, const RootLine &b) { return a.score > b.score; });
            lines = current;
            bestPv = lines[0].pv;
            bestScore = lines[0].score;
            auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 Clock::now() - start)
                                 .count();
            std::ostringstream info;
            for (int i = 0; i < multiLines; i++) {
                info << "info depth " << depth << " multipv " << (i + 1) << " score "
                     << scoreToUCI(lines[i].score) << " nodes " << g_nodeCount << " time "
                     << elapsedMs << " hashfull " << tt.hashfull() << " pv "
                     << pvToString(lines[i].pv) << "\n";
            }
            writeLine(info.str());
            if (timeUp(start, softMs)) break;
            continue;
        }

        std::vector<Move> pv;
        ctx.prevPv = bestPv;
        int score = searchRoot(board, depth, bestScore, pv, ctx);

        if (stop.load(std::memory_order_relaxed)) {
            // Aborted partway through this depth (time up, or an explicit
            // "stop"): the result only reflects some of the root moves,
            // not a fair comparison to the ones it never got to. Keep the
            // last *fully completed* depth's answer instead.
            break;
        }

        bestPv = pv;
        bestScore = score;

        auto elapsedMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        std::ostringstream info;
        info << "info depth " << depth << " score " << scoreToUCI(bestScore) << " nodes "
             << g_nodeCount << " time " << elapsedMs << " hashfull " << tt.hashfull() << " pv "
             << pvToString(bestPv) << "\n";
        writeLine(info.str());

        if (timeUp(start, softMs)) break;
        if (bestPv.empty()) break;  // checkmate/stalemate at the root: nothing to deepen into
    }

    // Safety net: never report "no move" if the position actually has one
    // (e.g. a movetime so small the depth-1 search itself got aborted).
    if (bestPv.empty()) {
        std::vector<Move> rootMoves = board.generateLegalMoves();
        if (!rootMoves.empty()) bestPv.push_back(rootMoves.front());
    }

    // Not part of the protocol's structured output ("info string" is free
    // text GUIs ignore); it's how the table's behavior in real games gets
    // measured.
    TTStats t = tt.stats;
    std::ostringstream ttLine;
    ttLine << "info string tt probes " << t.probes - ttBefore.probes << " hits "
           << t.hits - ttBefore.hits << " collisions " << t.collisions - ttBefore.collisions
           << " cutoffs " << t.cutoffs - ttBefore.cutoffs << " stores "
           << t.stores - ttBefore.stores << " evictions " << t.evictions - ttBefore.evictions
           << " illegal " << t.hashMoveIllegal - ttBefore.hashMoveIllegal << " hashfull "
           << tt.hashfull() << "\n";
    writeLine(ttLine.str());
#ifdef PLY_STACK_PROBE
    writeLine(StackProbe::report(probe, &thinkFrame));
#endif

    writeLine("bestmove " + (bestPv.empty() ? std::string("0000") : moveToUCI(bestPv.front())) + "\n");
    stop.store(true, std::memory_order_relaxed);
}

SearchResult negamaxReference(BitBoard board, int depth, ReferenceLeaves leaves,
                              uint64_t nodeLimit) {
    g_nodeCount = 0;
    g_refNodeLimit = nodeLimit;
    g_refAborted = false;
    std::atomic<bool> stop{false};
    std::vector<Move> pv;
    int score = negamaxReferenceRec(board, depth, 0, pv, stop, Clock::now(), 0, leaves);
    g_refNodeLimit = 0;

    SearchResult result;
    result.completed = !g_refAborted;
    result.score = score;
    result.nodes = g_nodeCount;
    result.hasMove = !pv.empty();
    if (result.hasMove) result.bestMove = pv.front();
    return result;
}

// This search's share of the table's counters, so a caller reusing one
// table across searches still gets per-search numbers.
static TTStats ttStatsSince(const TranspositionTable *tt, const TTStats &before) {
    if (!tt) return {};
    TTStats d = tt->stats;
    d.probes -= before.probes;
    d.hits -= before.hits;
    d.collisions -= before.collisions;
    d.cutoffs -= before.cutoffs;
    d.stores -= before.stores;
    d.evictions -= before.evictions;
    d.hashMoveIllegal -= before.hashMoveIllegal;
    return d;
}

SearchResult iterativeDeepening(BitBoard board, int depth, TranspositionTable *tt,
                                bool quiescence, bool seePruning, const Features &features) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    SearchContext ctx;
    History history;  // fresh per call, so bench is independent of position order
    ctx.stop = &stop;
    ctx.start = Clock::now();
    ctx.history = &history;
    ctx.tt = tt;
    ctx.quiescence = quiescence;
    ctx.seePruning = seePruning;
    ctx.features = features;
    const TTStats ttBefore = tt ? tt->stats : TTStats{};

    SearchResult result;
    std::vector<Move> bestPv;
    for (int d = 1; d <= depth; d++) {
        std::vector<Move> pv;
        ctx.prevPv = bestPv;
        result.score = searchRoot(board, d, result.score, pv, ctx);
        bestPv = pv;
        if (bestPv.empty()) break;
    }
    result.nodes = g_nodeCount;
    result.qnodes = ctx.qnodes;
    result.stats = ctx.stats;
    result.ttStats = ttStatsSince(tt, ttBefore);
    result.hasMove = !bestPv.empty();
    if (result.hasMove) result.bestMove = bestPv.front();
    return result;
}

SearchResult searchNodes(BitBoard board, uint64_t softNodes, uint64_t hardNodes,
                         TranspositionTable &tt, History &history) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    SearchContext ctx;
    ctx.stop = &stop;
    ctx.start = Clock::now();
    ctx.nodeLimit = hardNodes;
    ctx.tt = &tt;
    history.age();  // as think() does before each move
    ctx.history = &history;

    SearchResult result;
    std::vector<Move> bestPv;
    int bestScore = 0;
    for (int depth = 1; depth <= 64; depth++) {
        std::vector<Move> pv;
        ctx.prevPv = bestPv;
        const int score = searchRoot(board, depth, bestScore, pv, ctx);
        if (stop.load(std::memory_order_relaxed)) break;  // hard limit: keep the last full depth
        bestPv = pv;
        bestScore = score;
        if (bestPv.empty() || g_nodeCount >= softNodes) break;
    }
    if (bestPv.empty()) {  // only if even depth 1 didn't finish, or no legal move
        const std::vector<Move> moves = board.generateLegalMoves();
        if (!moves.empty()) bestPv.push_back(moves.front());
    }
    result.score = bestScore;
    result.nodes = g_nodeCount;
    result.qnodes = ctx.qnodes;
    result.stats = ctx.stats;
    result.hasMove = !bestPv.empty();
    if (result.hasMove) result.bestMove = bestPv.front();
    return result;
}

SearchResult alphaBeta(BitBoard board, int depth, const Move *rootOrdering,
                       TranspositionTable *tt, bool quiescence, bool seePruning,
                       const Features &features) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    std::vector<Move> pv;
    SearchContext ctx;
    History history;  // fresh per call, so bench is independent of position order
    ctx.stop = &stop;
    ctx.start = Clock::now();
    ctx.history = &history;
    ctx.tt = tt;
    ctx.quiescence = quiescence;
    ctx.seePruning = seePruning;
    ctx.features = features;
    const TTStats ttBefore = tt ? tt->stats : TTStats{};
    if (rootOrdering) ctx.prevPv.push_back(*rootOrdering);
    int score = alphaBetaRec(board, depth, 0, -INFINITY_SCORE, INFINITY_SCORE, pv, ctx, true);

    SearchResult result;
    result.score = score;
    result.nodes = g_nodeCount;
    result.qnodes = ctx.qnodes;
    result.stats = ctx.stats;
    result.ttStats = ttStatsSince(tt, ttBefore);
    result.hasMove = !pv.empty();
    if (result.hasMove) result.bestMove = pv.front();
    return result;
}

}  // namespace Search
