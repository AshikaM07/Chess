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
    // Owned by the caller (see History in search.h): the UCI loop keeps one
    // per game; bench and the tests pass a fresh one per search.
    History *history = nullptr;
    // Move-ordering diagnostics, reported by `bench`. Cheap enough (a few
    // increments per cutoff) to leave on permanently.
    CutoffStats stats;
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
    // DIAGNOSTIC (root exclusion): at the root, quiet moves keep generation
    // order. The root never cuts off, so it has no killers either; its move
    // order is therefore identical to step 3's, and so is the move played
    // at any fixed depth. Tests whether step 4's loss came from changing
    // which tied root move gets played. See docs/LOG.md on main.
    if (ply == 0) return 0;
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

    std::vector<Move> moves = board.generateLegalMoves();
    if (moves.empty()) {
        return board.inCheck(board.sideToMove()) ? -(MATE_SCORE - ply) : 0;
    }
    if (depth == 0) return Eval::evaluate(board);

    bool pvMoveFound = false;
    if (onPv && ply < static_cast<int>(ctx.prevPv.size())) {
        auto it = std::find(moves.begin(), moves.end(), ctx.prevPv[ply]);
        if (it != moves.end()) {
            std::rotate(moves.begin(), it, it + 1);
            pvMoveFound = true;
        }
    }
    orderMoves(board, ctx, ply, moves, pvMoveFound ? 1 : 0);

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
                if (i == 0) {
                    c.firstMove++;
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

// A material-only eval never comes remotely close to MATE_SCORE (even an
// absurd material imbalance is a few thousand, not 32000), so a wide
// margin safely tells a genuine mate score (a small ply-count-to-mate)
// apart from an ordinary one. Comparisons below are always against the raw
// returned score, never shifted -- a mate score's ply-dependence is exactly
// why alpha/beta themselves must never be adjusted by hand around it.
constexpr int MATE_PLY_THRESHOLD = 1000;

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

void think(BitBoard board, const Limits &limits, std::atomic<bool> &stop, History &history) {
    auto start = Clock::now();
    int budgetMs = timeBudgetMs(limits, board.sideToMove());
    int maxDepth = limits.depth > 0 ? limits.depth : 64;

    g_nodeCount = 0;
    std::vector<Move> bestPv;
    int bestScore = 0;

    history.age();
    SearchContext ctx;
    ctx.stop = &stop;
    ctx.start = start;
    ctx.budgetMs = budgetMs;
    ctx.history = &history;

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
                   << g_nodeCount << " time " << elapsedMs << " pv " << pvToString(bestPv) << "\n"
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

SearchResult iterativeDeepening(BitBoard board, int depth) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    History history;  // fresh per call, so bench is independent of position order
    SearchContext ctx;
    ctx.stop = &stop;
    ctx.start = Clock::now();
    ctx.history = &history;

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
    result.hasMove = !bestPv.empty();
    if (result.hasMove) result.bestMove = bestPv.front();
    return result;
}

SearchResult alphaBeta(BitBoard board, int depth, const Move *rootOrdering) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    std::vector<Move> pv;
    History history;
    SearchContext ctx;
    ctx.stop = &stop;
    ctx.start = Clock::now();
    ctx.history = &history;
    if (rootOrdering) ctx.prevPv.push_back(*rootOrdering);
    int score = alphaBetaRec(board, depth, 0, -INFINITY_SCORE, INFINITY_SCORE, pv, ctx, true);

    SearchResult result;
    result.score = score;
    result.nodes = g_nodeCount;
    result.hasMove = !pv.empty();
    if (result.hasMove) result.bestMove = pv.front();
    return result;
}

}  // namespace Search
