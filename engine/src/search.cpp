#include "search.h"
#include <algorithm>
#include <chrono>
#include <iostream>
#include "eval.h"

namespace Search {
namespace {

using Clock = std::chrono::steady_clock;

// Reset once per think() call; a node counter cheap enough to check every
// node without a syscall, so the actual clock read (comparatively
// expensive) only happens every 1024 nodes.
uint64_t g_nodeCount = 0;

bool timeUp(Clock::time_point start, int budgetMs) {
    if (budgetMs <= 0) return false;
    auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    return elapsed >= budgetMs;
}

int negamax(BitBoard &board, int depth, int ply, std::vector<Move> &pv, std::atomic<bool> &stop,
            Clock::time_point start, int budgetMs) {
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
        int score = -negamax(board, depth - 1, ply + 1, childPv, stop, start, budgetMs);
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

// Not adaptive yet (no tracking of how many moves are actually left, no
// panic time, no pondering) -- a fixed fraction of what's left plus most
// of the increment, refined once time management itself is the lesson.
int timeBudgetMs(const Limits &limits, Color side) {
    if (limits.movetimeMs > 0) return limits.movetimeMs;
    if (limits.infinite || limits.depth > 0) return 0;  // depth/explicit stop decide instead

    int myTime = (side == WHITE) ? limits.wtimeMs : limits.btimeMs;
    int myInc = (side == WHITE) ? limits.wincMs : limits.bincMs;
    if (myTime <= 0) return 0;

    return std::max(myTime / 30 + myInc / 2, 10);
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
// apart from an ordinary one.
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

void think(BitBoard board, const Limits &limits, std::atomic<bool> &stop) {
    auto start = Clock::now();
    int budgetMs = timeBudgetMs(limits, board.sideToMove());
    int maxDepth = limits.depth > 0 ? limits.depth : 64;

    g_nodeCount = 0;
    std::vector<Move> bestPv;
    int bestScore = 0;

    for (int depth = 1; depth <= maxDepth; depth++) {
        if (stop.load(std::memory_order_relaxed)) break;

        std::vector<Move> pv;
        int score = negamax(board, depth, 0, pv, stop, start, budgetMs);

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

uint64_t benchSearchNodes(BitBoard board, int depth) {
    g_nodeCount = 0;
    std::atomic<bool> stop{false};
    std::vector<Move> pv;
    negamax(board, depth, 0, pv, stop, Clock::now(), 0);  // budgetMs=0: no time limit
    return g_nodeCount;
}

}  // namespace Search
