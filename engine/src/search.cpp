#include "search.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include "eval.h"

namespace Search {
namespace {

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

// Weeks 1-2's search, exactly as written then: full width, no pruning, no
// move ordering. Left untouched on purpose -- it's the answer alphaBeta()
// below gets checked against, so it needs to stay simple enough to trust
// by inspection, the same reason Board (the mailbox array) never picked
// up bitboard-style optimizations either.
int negamaxReferenceRec(BitBoard &board, int depth, int ply, std::vector<Move> &pv,
                         std::atomic<bool> &stop, Clock::time_point start, int budgetMs) {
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
    if (depth == 0) return Eval::evaluate(board);

    int best = -INFINITY_SCORE;
    std::vector<Move> childPv;
    for (const Move &m : moves) {
        board.makeMove(m);
        int score =
            -negamaxReferenceRec(board, depth - 1, ply + 1, childPv, stop, start, budgetMs);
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
    TranspositionTable *tt = nullptr;  // nullptr: search without one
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
    static constexpr int kMaxPly = 128;
    std::array<std::array<Move, 2>, kMaxPly> killers{};
    // Move-ordering diagnostics, reported by `bench`. Cheap enough (a few
    // increments per cutoff) to leave on permanently.
    CutoffStats stats;
};

bool isQuiet(const Move &m) { return !m.isCapture() && !m.isPromotion(); }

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

// Ordering score for one move. Captures and queen promotions (1000+, by
// MVV-LVA), then this ply's two killers (900, 800), then every other quiet
// move (0). A killer only gets its bonus if it's quiet *here*: the same
// from/to could be a capture in this position, and then MVV-LVA already
// placed it.
int orderingScore(const BitBoard &board, const SearchContext &ctx, int ply, const Move &m) {
    int score = mvvLvaScore(board, m);
    if (score == 0 && isQuiet(m) && ply < SearchContext::kMaxPly) {
        if (m == ctx.killers[ply][0]) score = 900;
        else if (m == ctx.killers[ply][1]) score = 800;
    }
    return score;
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

// `onPv` is true only while every move from the root down to this node
// matches prevPv; once the search steps off that line, prevPv[ply] says
// nothing about this position and isn't used.
int alphaBetaRec(BitBoard &board, int depth, int ply, int alpha, int beta, std::vector<Move> &pv,
                  SearchContext &ctx, bool onPv) {
    pv.clear();

    if ((++g_nodeCount & 0x3FF) == 0 &&
        (ctx.stop->load(std::memory_order_relaxed) || timeUp(ctx.start, ctx.budgetMs))) {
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
    if (depth == 0) return Eval::evaluate(board);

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

    int best = -INFINITY_SCORE;
    std::vector<Move> childPv;
    int plainQuietsSearched = 0;  // non-killer quiet moves searched so far at this node
    for (size_t i = 0; i < moves.size(); i++) {
        const Move &m = moves[i];
        bool childOnPv = pvMoveFound && i == 0;
        board.makeMove(m);
        int score = -alphaBetaRec(board, depth - 1, ply + 1, -beta, -alpha, childPv, ctx, childOnPv);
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
            storeKiller(ctx, ply, m);
            break;
        }
        if (isQuiet(m) && !isKillerHere(m)) plainQuietsSearched++;
    }

    if (ctx.tt) {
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

// Reserved out of every budget for the unwind back to think()'s loop plus
// formatting and flushing "bestmove" -- without it, the internal deadline
// and the GUI's deadline are the same clock read used twice, and there's
// no time left for anything that has to happen *after* the search decides
// to stop. Small in absolute terms, but it's what turns "stop with zero
// slack" into "stop with room to actually finish."
constexpr int SAFETY_MARGIN_MS = 50;

// Not adaptive yet (no tracking of how many moves are actually left, no
// panic time, no pondering) -- a fixed fraction of what's left plus most
// of the increment, refined once time management itself is the lesson.
int timeBudgetMs(const Limits &limits, Color side) {
    if (limits.movetimeMs > 0) return std::max(limits.movetimeMs - SAFETY_MARGIN_MS, 1);
    if (limits.infinite || limits.depth > 0) return 0;  // depth/explicit stop decide instead

    int myTime = (side == WHITE) ? limits.wtimeMs : limits.btimeMs;
    int myInc = (side == WHITE) ? limits.wincMs : limits.bincMs;
    if (myTime <= 0) return 0;

    int budget = std::max(myTime / 30 + myInc / 2, 10);
    return std::max(budget - SAFETY_MARGIN_MS, 1);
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

void think(BitBoard board, const Limits &limits, std::atomic<bool> &stop, TranspositionTable &tt) {
    auto start = Clock::now();
    int budgetMs = timeBudgetMs(limits, board.sideToMove());
    int maxDepth = limits.depth > 0 ? limits.depth : 64;

    g_nodeCount = 0;
    std::vector<Move> bestPv;
    int bestScore = 0;

    SearchContext ctx;
    ctx.stop = &stop;
    ctx.start = start;
    ctx.budgetMs = budgetMs;
    ctx.tt = &tt;
    const TTStats ttBefore = tt.stats;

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
        if (budgetMs > 0 && depth > 1) {
            auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  Clock::now() - start)
                                  .count();
            if (elapsedMs > budgetMs / 2) break;
        }

        std::vector<Move> pv;
        ctx.prevPv = bestPv;
        int score = alphaBetaRec(board, depth, 0, -INFINITY_SCORE, INFINITY_SCORE, pv, ctx, true);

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
        std::cout << "info depth " << depth << " score " << scoreToUCI(bestScore) << " nodes "
                   << g_nodeCount << " time " << elapsedMs << " hashfull " << tt.hashfull()
                   << " pv " << pvToString(bestPv) << "\n"
                   << std::flush;

        if (timeUp(start, budgetMs)) break;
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
    std::cout << "info string tt probes " << t.probes - ttBefore.probes << " hits "
              << t.hits - ttBefore.hits << " collisions " << t.collisions - ttBefore.collisions
              << " cutoffs " << t.cutoffs - ttBefore.cutoffs << " stores "
              << t.stores - ttBefore.stores << " evictions " << t.evictions - ttBefore.evictions
              << " illegal " << t.hashMoveIllegal - ttBefore.hashMoveIllegal << " hashfull "
              << tt.hashfull() << "\n";

    std::cout << "bestmove " << (bestPv.empty() ? "0000" : moveToUCI(bestPv.front())) << "\n"
              << std::flush;
    stop.store(true, std::memory_order_relaxed);
}

SearchResult negamaxReference(BitBoard board, int depth) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    std::vector<Move> pv;
    int score = negamaxReferenceRec(board, depth, 0, pv, stop, Clock::now(), 0);

    SearchResult result;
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

SearchResult iterativeDeepening(BitBoard board, int depth, TranspositionTable *tt) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    SearchContext ctx;
    ctx.stop = &stop;
    ctx.start = Clock::now();
    ctx.tt = tt;
    const TTStats ttBefore = tt ? tt->stats : TTStats{};

    SearchResult result;
    std::vector<Move> bestPv;
    for (int d = 1; d <= depth; d++) {
        std::vector<Move> pv;
        ctx.prevPv = bestPv;
        result.score = alphaBetaRec(board, d, 0, -INFINITY_SCORE, INFINITY_SCORE, pv, ctx, true);
        bestPv = pv;
        if (bestPv.empty()) break;
    }
    result.nodes = g_nodeCount;
    result.stats = ctx.stats;
    result.ttStats = ttStatsSince(tt, ttBefore);
    result.hasMove = !bestPv.empty();
    if (result.hasMove) result.bestMove = bestPv.front();
    return result;
}

SearchResult alphaBeta(BitBoard board, int depth, const Move *rootOrdering,
                       TranspositionTable *tt) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    std::vector<Move> pv;
    SearchContext ctx;
    ctx.stop = &stop;
    ctx.start = Clock::now();
    ctx.tt = tt;
    const TTStats ttBefore = tt ? tt->stats : TTStats{};
    if (rootOrdering) ctx.prevPv.push_back(*rootOrdering);
    int score = alphaBetaRec(board, depth, 0, -INFINITY_SCORE, INFINITY_SCORE, pv, ctx, true);

    SearchResult result;
    result.score = score;
    result.nodes = g_nodeCount;
    result.stats = ctx.stats;
    result.ttStats = ttStatsSince(tt, ttBefore);
    result.hasMove = !pv.empty();
    if (result.hasMove) result.bestMove = pv.front();
    return result;
}

}  // namespace Search
