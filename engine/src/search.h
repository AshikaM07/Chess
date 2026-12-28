#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include "bitboard.h"
#include "tt.h"

// Phase 2. Weeks 1-2: plain negamax, material-only eval, iterative
// deepening for time management. Week 3: alpha-beta pruning alongside it
// (not replacing negamaxReference -- see DESIGN.md's "negamaxReference
// stays" entry).
namespace Search {

// Large enough that no real evaluation ever collides with it, small
// enough that MATE_SCORE - ply stays comfortably positive at any ply a
// search will reach.
constexpr int MATE_SCORE = 32000;
constexpr int INFINITY_SCORE = 32001;
// Any |score| within this many plies of MATE_SCORE is a mate score. A
// material-only eval never comes remotely close (even an absurd material
// imbalance is a few thousand, not 31000), so the margin is safe.
constexpr int MATE_PLY_THRESHOLD = 1000;

struct Limits {
    int depth = 0;        // go depth N; 0 = not set
    int movetimeMs = 0;    // go movetime N; 0 = not set
    int wtimeMs = 0, btimeMs = 0, wincMs = 0, bincMs = 0;
    int movesToGo = 0;     // go movestogo N; 0 = not set (sudden death or increment)
    bool infinite = false;
    // The UCI "Move Overhead" option: time reserved out of every limit for
    // the GUI's and the OS's latency (DESIGN.md, time management).
    int moveOverheadMs = 50;
    // The UCI "MultiPV" option: how many best lines think() reports, each
    // as "info ... multipv i ...". 1 (the default) is the ordinary search,
    // unchanged; above 1, each depth searches the root again per line with
    // the lines already found left out (DESIGN.md, MultiPV).
    int multiPV = 1;
};

// Week 14a: how long a move may take. The soft limit is the target: no new
// iteration starts past half of it, and the search stops between iterations
// once it's used. The hard limit is the guarantee: the search aborts there
// mid-iteration. 0 means no limit (depth, infinite, or no clock).
struct TimeBudget {
    int softMs = 0;
    int hardMs = 0;
};
TimeBudget timeBudget(const Limits &limits, Color side);

// History heuristic table: history[color][from][to] scores quiet moves by
// how often (and how deep) they caused beta cutoffs. Unlike killers, which
// are tied to one position and live inside a single search, history
// describes patterns that persist from move to move in a game, so it's
// owned by the caller and passed into think(): the UCI loop keeps one per
// game and clears it on "ucinewgame". Owning it outside the search keeps
// that cross-move memory explicit -- a search never carries hidden state,
// only what its caller deliberately hands it.
//
// Weeks 9-10 re-test: this is the Weeks 5-6 implementation (960c430),
// ported unchanged, to test whether the eval's distinct quiet-move values
// remove the tie-breaking problem that sank it (see docs/LOG.md).
class History {
public:
    // Kept below the killer ordering tier (see orderingScore), and small
    // enough that depth*depth increments can't overflow an int.
    static constexpr int kMax = 1'000'000;

    void clear();
    // Halves every entry. Called at the start of each search, so evidence
    // from recent moves outweighs evidence from many moves ago.
    void age();
    // A quiet move by `side` caused a beta cutoff with `depth` plies left.
    // Deep cutoffs prune bigger subtrees, hence depth*depth.
    void reward(Color side, const Move &m, int depth);
    int score(Color side, const Move &m) const { return table_[side][m.from()][m.to()]; }

private:
    int table_[2][64][64] = {};
};

// Runs iterative deepening alpha-beta on `board` (taken by value -- the
// caller's board stays untouched and safe to mutate from another thread)
// until `stop` is set or a depth/time limit is reached. Prints one UCI
// "info depth ... score ... nodes ... time ... pv ..." line per completed
// depth and a final "bestmove ..." line. Meant to run on its own thread so
// the UCI command loop stays free to react to "stop" instantly. `tt` is
// the caller's transposition table: the UCI loop keeps one per game (see
// DESIGN.md), a test can pass a fresh one.
void think(BitBoard board, const Limits &limits, std::atomic<bool> &stop, TranspositionTable &tt,
           History &history);

// How well move ordering is working. A beta cutoff on the first move
// searched means ordering put the refutation first; a late cutoff means
// it didn't, split by what the refuting move was (a capture/promotion, or
// a quiet move). Well-ordered alpha-beta cuts on the first move in roughly
// 85-90%+ of cutoff nodes.
//
// Reported twice: over all nodes, and over interior nodes only (2+ plies
// left). With a material-only eval, nodes one ply above the leaves cut on
// almost any first move that doesn't hang material, and they dominate the
// count, so the all-nodes rate flatters the ordering. The interior rate is
// the one that shows whether ordering is actually finding the refutation.
struct CutoffCounts {
    uint64_t cutoffs = 0;
    uint64_t firstMove = 0;
    uint64_t lateCapture = 0;
    uint64_t lateQuiet = 0;
    uint64_t byKiller = 0;  // cutoffs where the refuting move was a killer (any position)
    // Late quiet cutoffs where another non-killer quiet move was searched
    // first: ordering among plain quiet moves got it wrong. The only part of
    // lateQuiet that reordering quiet moves (e.g. a history heuristic) can
    // fix -- the rest came after a capture or a killer, which are ordered
    // ahead of plain quiet moves by design.
    uint64_t lateQuietAfterQuiet = 0;
    // First-move cutoffs where that first move came from the TT (the hash
    // move), rather than from the previous PV or plain ordering.
    uint64_t byHashMove = 0;
    // Cutoffs at nodes where the hash move went first, whichever move then
    // cut: byHashMove / hashMoveFirst is how often the hash move, when
    // there is one, is the refutation.
    uint64_t hashMoveFirst = 0;

    CutoffCounts &operator+=(const CutoffCounts &o) {
        cutoffs += o.cutoffs;
        firstMove += o.firstMove;
        lateCapture += o.lateCapture;
        lateQuiet += o.lateQuiet;
        byKiller += o.byKiller;
        lateQuietAfterQuiet += o.lateQuietAfterQuiet;
        byHashMove += o.byHashMove;
        hashMoveFirst += o.hashMoveFirst;
        return *this;
    }
};

struct CutoffStats {
    CutoffCounts all;
    CutoffCounts interior;  // nodes with depth >= 2 remaining
    // PVS (Weeks 11-13): null-window searches of non-first moves at nodes
    // with an open window, and how many of them failed high inside the
    // window and had to be searched again with the full one.
    uint64_t nullWindowSearches = 0;
    uint64_t reSearches = 0;
    // Null-move pruning: passes tried (every guard satisfied), and how
    // many of them failed high and cut the node off.
    uint64_t nullMoveTries = 0;
    uint64_t nullMoveCutoffs = 0;
    // Late move reductions: moves searched at reduced depth, and how many
    // of them beat alpha anyway and were searched again at full depth.
    uint64_t lmrReduced = 0;
    uint64_t lmrReSearches = 0;
    // Reverse futility pruning: nodes failed high on the static eval alone.
    uint64_t rfpCutoffs = 0;
    // Futility pruning: quiet moves skipped at frontier nodes.
    uint64_t futilityPruned = 0;
    // Deepest ply the main search (not quiescence) reached.
    int maxPly = 0;
    // Aspiration windows: root searches started with a narrow window, and
    // how many times one failed low or high and had to be searched again.
    uint64_t aspirationSearches = 0;
    uint64_t aspirationFailLow = 0;
    uint64_t aspirationFailHigh = 0;
    // Nodes scored as draws by repetition or by the fifty-move rule.
    uint64_t repetitionDraws = 0;
    uint64_t fiftyMoveDraws = 0;
    uint64_t insufficientMaterialDraws = 0;
    // Invariant counters (tests assert they stay 0). LMR: reductions of a
    // move that must never be reduced, a reduced depth below 1, and a
    // reduced move that beat alpha without a full-depth re-search.
    uint64_t lmrReducedCapture = 0;
    uint64_t lmrReducedKiller = 0;
    uint64_t lmrReducedCheck = 0;
    uint64_t lmrReducedInCheck = 0;
    uint64_t lmrReducedEarly = 0;     // among the first three moves
    uint64_t lmrReducedTooDeep = 0;   // reduced depth < 1
    uint64_t lmrBeatAlphaNoReSearch = 0;
    // Null move: tries in check, at PV nodes, without a non-pawn piece, right
    // after another null move, with a reduction other than R = 2 / 3, and
    // null cutoffs that returned a mate score.
    uint64_t nullTriedInCheck = 0;
    uint64_t nullTriedAtPv = 0;
    uint64_t nullTriedPawnsOnly = 0;
    uint64_t nullTriedAfterNull = 0;
    uint64_t nullWrongReduction = 0;
    uint64_t nullCutoffMateScore = 0;

    CutoffStats &operator+=(const CutoffStats &o) {
        all += o.all;
        interior += o.interior;
        nullWindowSearches += o.nullWindowSearches;
        reSearches += o.reSearches;
        nullMoveTries += o.nullMoveTries;
        nullMoveCutoffs += o.nullMoveCutoffs;
        lmrReduced += o.lmrReduced;
        lmrReSearches += o.lmrReSearches;
        rfpCutoffs += o.rfpCutoffs;
        futilityPruned += o.futilityPruned;
        maxPly = std::max(maxPly, o.maxPly);
        aspirationSearches += o.aspirationSearches;
        aspirationFailLow += o.aspirationFailLow;
        aspirationFailHigh += o.aspirationFailHigh;
        repetitionDraws += o.repetitionDraws;
        fiftyMoveDraws += o.fiftyMoveDraws;
        insufficientMaterialDraws += o.insufficientMaterialDraws;
        lmrReducedCapture += o.lmrReducedCapture;
        lmrReducedKiller += o.lmrReducedKiller;
        lmrReducedCheck += o.lmrReducedCheck;
        lmrReducedInCheck += o.lmrReducedInCheck;
        lmrReducedEarly += o.lmrReducedEarly;
        lmrReducedTooDeep += o.lmrReducedTooDeep;
        lmrBeatAlphaNoReSearch += o.lmrBeatAlphaNoReSearch;
        nullTriedInCheck += o.nullTriedInCheck;
        nullTriedAtPv += o.nullTriedAtPv;
        nullTriedPawnsOnly += o.nullTriedPawnsOnly;
        nullTriedAfterNull += o.nullTriedAfterNull;
        nullWrongReduction += o.nullWrongReduction;
        nullCutoffMateScore += o.nullCutoffMateScore;
        return *this;
    }
};

// Search features that can be switched off (Weeks 11-13). Everything is on
// by default, which is what play and bench use; tests switch off the ones
// that would stop the search matching negamaxReference exactly (see
// DESIGN.md, "Search (Weeks 11-13)"). PVS is exact, so the differential
// tests keep it on; its switch exists so bench can measure its saving.
struct Features {
    bool pvs = true;
    bool nullMove = true;  // unsound: off in the exact tests
    bool lmr = true;       // unsound: off in the exact tests
    bool reverseFutility = true;  // unsound: off in the exact tests
    bool futility = true;         // unsound: off in the exact tests
    bool aspiration = true;       // exact without a TT; see DESIGN.md
    bool repetition = true;       // all draw rules (repetition, fifty moves, insufficient
                                  // material); off in the exact tests (the reference has none)
};

struct SearchResult {
    int score = 0;
    Move bestMove;      // default (a1a1, quiet) if hasMove is false
    bool hasMove = false;
    uint64_t nodes = 0;
    uint64_t qnodes = 0;  // of which quiescence nodes
    // False only for a negamaxReference() that hit its node limit: then
    // score and move mean nothing.
    bool completed = true;
    CutoffStats stats;  // filled in by alpha-beta searches only
    TTStats ttStats;    // this search's share of the table's counters
};

// Full-width negamax, no pruning, no move ordering -- the trusted
// reference implementation alphaBeta() is checked against at every depth.
// Deliberately left exactly as Weeks 1-2 wrote it (see DESIGN.md), apart
// from what its leaves do.
//
// What the reference does at depth 0 (Weeks 7-8): the static eval, as
// before quiescence; a textbook alpha-beta quiescence, with or without the
// same SEE pruning rule the engine uses; or the full-width quiescence
// that is its literal definition. See search.cpp.
enum class ReferenceLeaves { STATIC_EVAL, QUIESCENCE, QUIESCENCE_SEE, QUIESCENCE_FULL_WIDTH };

// `nodeLimit` (0 = none) caps the full-width quiescence, which can take
// exponential time in tactical positions; see `completed`.
SearchResult negamaxReference(BitBoard board, int depth,
                              ReferenceLeaves leaves = ReferenceLeaves::QUIESCENCE_SEE,
                              uint64_t nodeLimit = 0);

// Negamax with alpha-beta pruning at a fixed (-INFINITY_SCORE,
// INFINITY_SCORE) window from the root. Returns the exact same score and
// best move as negamaxReference() for the same position/depth -- pruning
// changes how much of the tree gets visited, never the answer -- verified
// in search_differential_test.cpp. `rootOrdering`, if given, is tried
// first among the root's legal moves (the previous iteration's best move,
// during iterative deepening): the cheapest move-ordering gain, and the
// only ordering this phase does.
//
// `tt`, if given, is used (and filled) by the search; nullptr searches
// without one. Either way the score must match the reference at depths
// 1-4 -- see DESIGN.md for why a TT can't change it there.
// `quiescence` false returns the static eval at depth 0, as before Weeks
// 7-8; `seePruning` false searches every capture in quiescence, as before
// SEE. Both for tests only; play always uses both.
SearchResult alphaBeta(BitBoard board, int depth, const Move *rootOrdering = nullptr,
                       TranspositionTable *tt = nullptr, bool quiescence = true,
                       bool seePruning = true, const Features &features = {});

// A node-limited search (training data, tools/datagen.cpp): iterative
// deepening that starts no new depth once softNodes are searched, and
// aborts a depth at hardNodes (keeping the last complete depth). Uses and
// keeps the caller's TT and history, as consecutive moves of a game do.
// Single-threaded and deterministic: the same position, table and history
// give the same result.
SearchResult searchNodes(BitBoard board, uint64_t softNodes, uint64_t hardNodes,
                         TranspositionTable &tt, History &history);

// Iterative deepening from depth 1 to `depth` with no clock -- the same
// search think() plays with (including move ordering carried from one
// iteration to the next), minus time management. What `bench` measures,
// so an ordering change that only pays off across iterations still shows
// up in the bench node count. `tt` as for alphaBeta(); bench passes one,
// cleared before each position.
SearchResult iterativeDeepening(BitBoard board, int depth, TranspositionTable *tt = nullptr,
                                bool quiescence = true, bool seePruning = true,
                                const Features &features = {});

}  // namespace Search
