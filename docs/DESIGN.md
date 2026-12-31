# Design Decisions

Why things are built the way they are, not what they do — the code and
`docs/LOG.md` cover the what. One entry per decision that wasn't obvious.

## Texel tuning (Week 15)

Decided before building the dataset.

**What gets tuned: 770 weights,** middlegame and endgame separately:
- material (P, N, B, R, Q): 10;
- piece-square tables: pawn on ranks 2-7 (96), N, B, R, Q, K (640);
- isolated pawn (2), passed pawn by rank 2-7 (12);
- mobility weight per N, B, R, Q (8), bishop pair (2).

**Kept fixed:** the phase weights (not linear in the eval) and the
mobility centres (offsets that material absorbs). A piece's material value
and its table's mean carry the same information, so after tuning each
table's mean is moved into material. The eval is unchanged by that, but
the material values become readable.

**Why this works as plain linear regression:** every term is a weight
times a count (pieces, squares, isolated pawns, passed pawns by rank,
mobility minus its centre, the pair), blended by phase. So each position
is reduced once to its counts and phase, and the tuner never calls the
engine again: the gradient is exact and cheap. Adam, single-threaded,
full batch. Not the classic one-weight-at-a-time local search, which needs
two full evals of the dataset per weight per step.

**Data: about 300k quiet positions from our own 10+0.1 games** on the
500-position book (no new games).
- **Labels:** 1 / 0.5 / 0 from the game result.
- **Quiet:** side to move not in check, quiescence score equal to the
  static eval, no mate score (in quiescence or in the PGN's recorded
  search score), |eval| ≤ 1000.
- **Skipped:** the first 8 plies after the book position.
- **Split by book opening, not by game:** 450 openings train, 50
  validation. Every SPRT reuses the same 500 positions, so a per-game
  split would put the same opening in both sets and make validation error
  look too good.
- **About 20 positions per game,** so no single game contributes dozens of
  near-duplicates.

**Fit K first,** with the weights fixed, and freeze it. Then tune with a
small L2 penalty pulling each weight toward its current (PeSTO) value,
its strength chosen on validation error: rarely seen squares can't drift
to noise. Early stop when validation error stops improving.

**Sanity checks before any game is played:** piece order P < N ≈ B < R < Q
in both phases, signs as expected (isolated negative, passed rising with
rank, mobility positive), no table entry moving by more than about
100 cp, and the rounded integer weights giving the same validation error.

**Prediction, written before tuning: +5 to +25 Elo** at 10+0.1 vs. main.
The PSTs are already Texel-tuned (on another engine's games), so most of
the gain should come from the hand-set terms (pawn structure, mobility,
bishop pair) and from fitting material to this engine's search. Above
+25 would be a surprise worth a harness check, and so would a loss.

**Re-checks on top of the tuned base** (LOG 2026-10-04): doubled pawns,
rooks on open/semi-open files, king shield v2 and the bishop pair each
get added (or removed) as one extra term, and are judged by their tuned
weight and validation error with and without them. No SPRT for any of
them without a separate decision.

## Time management (Week 14)

Decided before writing the code.

**What exists:**
- **One budget per move:** time / 30 + increment / 2, minus a fixed 50 ms
  safety margin.
- **It serves as both soft and hard limit.** No new iteration starts once
  half of it is used, and the search aborts when all of it is.
- **Nothing more:** no `movestogo`, and nothing that reacts to how the
  search is going.
- **Track record:** every SPRT so far ran at 10+0.1 with **0 time
  losses**, so the current scheme is safe at that time control. It's also
  crude. A stable position spends as long as a sharp one, and a move that
  just changed gets no extra time.

**Two steps, each with its own design check and SPRT, in this order:**

### 14a. The time-loss margin: separate soft and hard limits, and a move overhead

- **Two limits instead of one:**
  - **Soft limit:** the current budget. No new iteration starts past
    half of it, as now.
  - **Hard limit:** the in-search abort, at 3 × the soft limit, but never
    more than (remaining time − move overhead) / 4. Splitting them is what
    14b needs: early stop and extension both act on the soft limit, and
    the hard limit is the guarantee.
- **`Move Overhead` becomes a UCI option** (default 50 ms, range 0-1000),
  replacing the fixed constant. It's subtracted from every limit. The
  GUI's and the OS's latency vary by machine, and this is the
  conventional knob for it.
- **`movestogo` is honoured:** time / (movestogo + 2) instead of time /
  30 when given. That's for repeating time controls; fastchess at 10+0.1
  never sends it.
- **Low-time floor:** below 1 s left, the soft limit is capped at time /
  20 and the hard limit at time / 8. Then a long iteration can't take the
  last of the clock.

**Tests:**
- **`timeBudget` unit tests:**
  - soft ≤ hard;
  - hard ≤ (remaining − overhead) / 4;
  - both positive;
  - the low-time floor applies;
  - `movestogo` changes the soft limit;
  - movetime and infinite are unaffected.
- **A UCI test:** `go wtime 100 btime 100 winc 0 binc 0` returns
  `bestmove` within 100 ms − overhead. Several runs, the worst reported.
- **Stress match, the real check:** 1+0.01 at 8 threads, 1,000 games,
  time losses counted, **before and after**. 10+0.1 can't show a margin
  problem: none has happened there.

**Prediction:**
- **At 10+0.1: no Elo change** (0 ± 5). The soft limit is unchanged and the
  hard limit only matters in rare long iterations.
- **SPRT: [-3, 1], "not harmful".**
- **The stress match should show the difference:** the current engine
  will lose some games on time at 1+0.01, and 14a should lose none. If the
  current engine already loses none, 14a is insurance, logged as such.

### 14b. Stable-best-move early stop, and extension when the move changes

- **Stability counter:** after each completed iteration, count how many
  consecutive iterations have kept the same best move.
- **The scale:** the soft limit is multiplied by a factor from that count.
  - **Unchanged for 1, 2, 3, 4+ iterations:** × 1.0, 0.8, 0.65, 0.5. A
    move that keeps winning the search doesn't need the full budget.
  - **Just changed:** × 1.3. The search is unsettled, so more time is
    worth it, up to the hard limit.
  - **Score dropped by more than 50 cp since the previous iteration:**
    another × 1.2, for a position going wrong.
- **The check stays where it is:** "no new iteration past half the
  scaled soft limit". The hard limit from 14a is untouched, so nothing
  here can cause a time loss.
- **From depth 6 only:** below that, the best move changes too often to
  mean anything.
- **The factors are conventional and untuned,** like every margin here.
  Week 15 or later can tune them.

**Tests:**
- **Unit tests of the scale function:** monotone in stability; the
  extension for a changed move; the score-drop extension; never above
  the hard limit.
- **Behaviour check (no match):** on the 300 game positions with a fixed
  clock (`go wtime 10000 winc 100`), the average time used per move. It
  should fall in stable positions and rise when the best move changes
  between iterations. The engine's own info lines tell which positions
  are which.
- **Stress match** at 1+0.01: still no time losses.

**Prediction:**
- **SPRT [0, 5] at 10+0.1: +10 to +25.**
- **Where it comes from:** the time saved on easy moves goes to the hard
  ones later in the same game, and the extension buys depth exactly where
  the best move is unsettled.
- **If it's under +5:** check the average time per move against the
  current engine. If it spends less overall, the saved time isn't being
  used, which is a factor problem, not a concept problem.

## Repetition detection and the fifty-move rule

Decided before writing the code.

**The gap:** the search has never known that a repeated position is a
draw.
- **In the PVS SPRT,** fastchess warned 208 times in 1,000 games that an
  engine's PV continued past a threefold repetition.
- **When ahead,** the engine can walk into a draw it doesn't see coming.
- **When behind,** it can't aim for a perpetual check or a repetition it
  could force.
- **Two features depend on it:** null move's note (an irreversible
  boundary) and the check-extension entry (cross-check lines with
  nothing to end them) both deferred to this.

**What counts as a draw in search:**
- **A repetition: the current position occurred before, with the same
  side to move, since the last irreversible move.** Twofold, not
  threefold: inside the search, if a position can be repeated once, the
  side that wants the draw can usually repeat it again. Waiting for the
  third occurrence wastes depth finding out. This applies equally to
  positions inside the search tree and positions from the game's history
  before the root (the moves sent with `position ... moves`). It's the
  common engine convention, simpler than separate rules for each.
- **The fifty-move rule:** halfmove clock ≥ 100 is a draw, unless the
  side to move is checkmated (mate takes precedence, as in the rules).
- **Score 0.** No contempt (a draw valued below 0 for the stronger side);
  that's a second variable, for later.
- **Never at the root.** The root must return a move. Its children that
  repeat a game position score 0, which is how the engine sees "this move
  allows a draw".
- **Not in quiescence.** Captures and promotions are irreversible. The
  only quiet moves there are evasions in check, and the ply cap already
  bounds those.

**How:**
- **`BitBoard::isRepetition()`** scans the undo history, which already
  stores each earlier position's hash. It looks back 2, 4, 6... plies
  (same side to move) as far as the halfmove clock: nothing before the
  last capture or pawn move can recur. That costs at most clock/2 hash
  comparisons per node, and usually very few.
- **A null move is an irreversible boundary:** `makeNullMove` sets the
  halfmove clock to 0 (unmake restores it). So a scan never reaches
  across a pass, and a null-move line can't fake a repetition with the
  real line above it. The fifty-move count also restarts there, which
  is harmless in search.
- **The check sits in `alphaBetaRec`, after the hard ply guard** and
  before the TT probe. A drawn position is never looked up or stored.
- **Its own switch,** `Features::repetition`, off in the exact
  differential tests. The reference negamax has no repetition rule, and
  within 4 plies a knight out and back by both sides already reaches one.
  It stays untouched (the "negamaxReference stays" entry).

**The TT caveat, stated:** a draw score depends on the path, not just
the position. A position searched once inside a repeating line stores a
0 that's wrong when it's reached by another path, and the opposite. All
engines with a TT live with this graph-history interaction. The draw
isn't stored at the repeated node itself, but its parents' bounds can
carry it. This isn't fixed here, only noted.

**Tests:**
- **Board level:**
  - Nf3 Nf6 Ng1 Ng8 repeats the start position for White to move;
  - one move earlier it doesn't;
  - a pawn move in between stops the scan;
  - a null move is a boundary;
  - the halfmove clock reads correctly through a null move and its
    unmake.
- **Fifty-move rule:**
  - clock 99, then a quiet move: draw;
  - a mate delivered on the hundredth half-move still scores as mate.
- **Search:**
  - **Perpetual check:** a side down a queen with a perpetual available
    scores 0 at depths where the line closes. Without detection, it
    scores the material deficit.
  - **The other side:** when a move would repeat a game position, the
    winning side avoids it. The `position ... moves` history makes that
    move score 0, and a better one exists.
- **Planted bugs:**
  - wrong parity (scan steps of 1);
  - the scan crossing an irreversible move;
  - a null move not being a boundary;
  - a draw at the root (no move returned);
  - the fifty-move rule off by one (99 or 101);
  - mate not taking precedence at clock 100.
- **The exact differential tests** run with repetition off.
- **Pre-SPRT check:** how often the engine now reports a 0 in positions
  from the PVS SPRT games where fastchess flagged a PV through a
  repetition.

**Prediction:**
- **Bench nodes:** small, within ±5%. Repetitions are rare in bench
  positions searched from scratch with no game history.
- **SPRT** [0, 5] at 10+0.1: **+10 to +40.** The 208 warnings per 1,000
  games show the blind spot is hit often. Most of the gain should come
  from not walking into draws from winning positions, and some from
  finding perpetuals.
- **The draw rate should drop for the side that's ahead,** checked in
  the games: the share of games drawn by threefold repetition when the
  new engine's last score before the draw was above +100.

## Search (Weeks 11-13): what each feature is allowed to change, and how each is tested

Decided before writing any of the code.

**Six features, one at a time, each with its own SPRT against the
previous main:** principal variation search, null-move pruning, late
move reductions, reverse futility and futility pruning, check
extensions, aspiration windows. The order is the roadmap's. It also
roughly follows dependency: LMR and null move both lean on the null
windows PVS introduces, and aspiration windows go last because their
cost depends on how stable the scores of everything before them are.

**Two kinds of feature, tested differently:**

| Kind | Features | What must stay true | How it's tested |
|---|---|---|---|
| Exact | PVS; aspiration windows (with re-search on failure) | the root score equals plain alpha-beta's at the same depth | the existing differential tests against `negamaxReference`, unchanged, with the feature **on** |
| Changes the tree on purpose | null move, LMR, futility, check extensions | nothing exact: they prune, shorten or deepen branches | a switch to turn each off, so the exact tests still run with it off; plus feature-specific tests (positions where it must *not* fire, e.g. zugzwang for null move) and fixed-node or fixed-depth tactical checks |

**One options struct, not more boolean parameters.** `alphaBeta()` and
`iterativeDeepening()` already take `quiescence` and `seePruning` as
trailing booleans; six more would be unreadable at the call sites. They
get a `Search::Features` struct (all on by default, so play and bench
use everything), and the differential tests switch off exactly the
unsound features. PVS gets a switch too, though it's exact, so bench can
measure its node saving in one binary.

**Every SPRT uses [0, 5], the "clearly better" bounds.** All six are
meant to gain, not just to be harmless. A search change mainly buys
depth, so each one's pre-SPRT checks include the bench node count and
the average depth reached in a short fixed-time sample, and its SPRT
report includes the depth-by-block table, as for every match since the
throttling fix.

## Principal variation search (Weeks 11-13, step 1)

Decided before writing the code.

**What it does:** at each node, the first move (the PV or hash move,
when ordering is good, nearly always the best) gets the full (alpha,
beta) window. Every later move gets a *null window* (alpha, alpha + 1),
which only asks "does this beat alpha?". That's cheaper, because a null
window cuts off more. When the answer is yes (alpha < score < beta), the
move is re-searched with the full window to get its real value.

**Why it's exact:** a null-window search that fails low proves the move
is no better than alpha, and the plain search would have discarded it
too. One that fails high with score ≥ beta proves a cutoff, as the plain
search would. Anything in between is re-searched with the plain
window. So the root score is unchanged, and the existing differential
tests (static leaves depths 1-4, quiescence and quiescence+SEE depths
1-2, with and without the TT, and through iterative deepening) must
still pass with PVS on. The TT doesn't break this. Every bound it stores
is still a correct bound on the same fixed-depth value, which is the
argument already made in the TT entry.

**The best move can still change, but only between equals.** With a TT,
null-window searches store different bounds, so later iterations order
differently, and two moves of equal score can swap. The differential
test already allows that and checks the substitute reaches the
reference score.

**Implementation decisions:**
- **Re-search condition `score > alpha && score < beta`.** At a node
  that is itself in a null window, beta = alpha + 1, so the condition is
  never true and there's no re-search. That's correct: the null window
  *is* the full window there.
- **The re-search uses the full (alpha, beta) window, with alpha already
  raised by earlier moves.** It doesn't use (score, beta), the
  "fail-soft re-search with the null-window score as the new alpha"
  shortcut. That's sound only if the two searches agree on the bound,
  which TT hits at different depths can break, and it adds a case to
  reason about for an unmeasured saving.
- **The first move is index 0 after ordering**, whatever put it there
  (PV move, hash move or best capture).
- **The root is no different from any other node:** move 0 gets the
  full window, the rest null windows. Root ties are unaffected: a later
  root move only replaces the best if its null-window search fails high,
  which needs a strictly greater score, the same `score > best` rule as
  now.
- **Fail-soft is unchanged.** A null-window search that fails low
  returns an upper bound below alpha. It can become `best` only when
  every move fails low, which is exactly when the node stores an UPPER
  bound and no move, as now.
- **Killers and history only reward real cutoffs (score ≥ beta of the
  node's own window).** A null-window fail-high that a re-search then
  confirms below beta isn't a cutoff and isn't rewarded. The inner
  null-window nodes reward their own cutoffs, as any node does.

**Tests:**
- **The differential tests, unchanged, with PVS on.** These are the
  correctness test.
- **Planted bugs**, each of which the differential tests must catch:
  - no re-search (keep the null-window score);
  - re-search with the null window again;
  - re-search only when score ≥ beta (the condition flipped);
  - a null window of (alpha − 1, alpha) instead of (alpha, alpha + 1).
- **Bench: node count with PVS on and off**, in one binary via the
  switch.

**Predictions:**
- **Bench nodes (depth 5) fall by 10-30%.** Move ordering is good (the
  first move cuts at about 90% of interior cut nodes), so most later
  moves fail low cheaply. The saving grows with depth. At depth 5 the
  re-searches still cost a noticeable share.
- **Re-search rate: under 10% of null-window searches** fail high and
  need a re-search. Above that, ordering is worse than the cutoff stats
  suggest, and the saving should be small.
- **Elo: +10 to +35** on [0, 5]. Fewer nodes means more depth in the
  same time, about a quarter of a ply at a 20-30% saving. On its own
  that's worth roughly 10-30 Elo here. The larger gain from PVS comes
  later, because null move and LMR build on its null windows. Below +5,
  check whether the re-search rate is high (bad ordering at non-PV
  nodes) or the TT is losing PV entries to null-window bounds.

## Null-move pruning (Weeks 11-13, step 2)

Decided before writing the code.

**What it does:** before searching any moves at a node, let the side to
move pass. If the opponent, given a free move, still can't bring the
score below beta in a reduced-depth search, the real position (where
the side to move gets to move) is almost certainly at least as good, so
the node fails high without searching a single real move. The
assumption is that having the move is worth something. That's wrong in
**zugzwang**, where every legal move makes things worse and passing
would be the best "move". Then null move prunes a node that should fail
low.

**When it's tried (all must hold):**
- **Not at the root, and not at a PV node** (only where beta = alpha + 1,
  i.e. inside PVS's null windows). PV nodes are few, and exact values
  there are what the PV is made of.
- **Not in check.** Passing while in check is illegal, and the position
  would have nothing in common with a real one.
- **Depth ≥ 3**, so the reduced search has at least one ply before
  quiescence.
- **Not right after another null move.** Two passes in a row would just
  be the same position searched shallower.
- **Static eval ≥ beta.** If the side to move is already below beta,
  passing is very unlikely to keep it above. This is the usual cheap
  filter, and it saves the null search where it would almost always fail.
- **The side to move has a knight, bishop, rook or queen.** This is
  the zugzwang guard the roadmap asks for. Zugzwang decides most pawn
  endings (opposition, triangulation, the trébuchet), and with only king
  and pawns there's almost never a spare tempo move. With a piece there
  usually is one, so passing is a fair approximation. The guard checks
  the side that passes, since that's the side whose zugzwang matters.
  No verification search for the remaining zugzwang cases (e.g. some
  rook endings): it's a second mechanism with its own cost, and the
  pawn-ending guard covers the common case.

**Reduction: R = 2, or 3 at depth > 6** (Heinz's adaptive null move).
After PVS, games reach roughly 7 plies, so both values are in play. A
fixed R = 3 at depth 3-6 would drop the null search straight into
quiescence (depth 0) and miss shallow threats. Week 15 or later can
tune it.

**The null search:** depth − 1 − R, window (−beta, −beta + 1), the
opponent to move, en passant square cleared.
- **If it returns ≥ beta, the node returns that score**, except a mate
  score, which is clamped to beta. A "mate" found after a pass isn't a
  mate that can actually be forced, so it mustn't be reported or
  stored as one.
- **No TT store for the null cutoff.** The node returns before it has a
  best move, and storing a lower bound with no move is a decision to
  measure later, not to mix into this one.

**Board support:** `BitBoard::makeNullMove()` and `unmakeNullMove()`
flip the side to move, clear the en passant square, update the hash
incrementally, and push and pop the undo record like a real move.
Everything else (pieces, castling rights, clocks) is untouched.

**No repetition detection yet.** The search doesn't detect repetitions
at all, so null moves can't create false repetitions. When repetition
detection arrives, a null move must count as an irreversible move (no
repetition across it).

**Tests:**
- **Null move on the board:** the incremental hash equals the
  from-scratch hash and the hash of the same FEN with the side flipped
  and en passant cleared; unmake restores the FEN and hash exactly,
  including from a position with an en passant square.
- **The exact differential tests** run with null move off (it can't
  match a full-width search at fixed depth). With it on, they're
  expected to differ somewhere, and how often is reported, not asserted.
- **Zugzwang test:** pawn endings where the side to move is in zugzwang
  (found by searching for positions where an unguarded null move
  changes the score). With the guard, the search gives the same score
  with null move on and off. **Planted bug:** removing the pawn-only
  guard must make this test fail. If no such position can be found,
  the guard is untestable and that's logged, not assumed.
- **Mate positions:** the existing mate-in-N tests still pass with null
  move on (a mate threat is exactly what a pass reveals, so they should).
- **Tactical agreement:** best move with null move on vs. off at fixed
  depth on the bench positions, reported as a rate. Disagreements aren't
  bugs, but a low rate (under ~70%) would be checked by hand.
- **More planted bugs:** null search with the full window (−beta,
  −alpha) at PV nodes; no reduction (R = 0); null move allowed in
  check. These are checked against the tests above and the bench node
  count, since none of them changes an exact test.

**Predictions:**
- **Bench nodes (depth 5): −30 to −60%**, and a larger saving at depth
  7, since the reduction pays more with depth.
- **Null-move cutoff rate:** most tried null moves cut (well over half),
  because the eval ≥ beta filter selects nodes that are already winning.
- **Elo: +30 to +90** on [0, 5]. This is usually the largest single
  search gain after alpha-beta and the TT, because it cuts whole subtrees
  at the many nodes where one side is clearly ahead. If it's under +15,
  check how often it fires (the guards may be too strict) and the
  zugzwang mechanism in losses: lost pawn endings that the engine
  without null move held.

## Late move reductions (Weeks 11-13, step 3)

Decided before writing the code.

**What it does:** with good ordering, moves late in the list rarely turn
out best. The cutoff stats say the first move cuts at about 99% of
interior cut nodes. So late, quiet moves are searched to a reduced depth
first, inside PVS's null window. Only if one of them unexpectedly beats
alpha is it searched again at full depth. A wrong reduction costs one
re-search. A right one saves most of a subtree.

**Which moves are reduced (all must hold):**
- **Depth ≥ 3 at the node**, so the reduced search is at least one ply.
- **Move number ≥ 4** (index 3 onwards, counting from 0). The first
  three, normally the hash move, the best captures and the killers, are
  always searched in full.
- **Quiet:** not a capture or promotion. Captures are ordered by MVV-LVA
  and already filtered by SEE in quiescence. A late capture is usually a
  losing one, but those are what tactics are made of, and reducing them
  is a separate decision.
- **Not a killer.** Killers are ordered early anyway. This only matters
  when captures push them past index 3.
- **The node isn't in check** (every evasion matters, and there are few),
  **and the move doesn't give check.** Checks are the forcing moves that
  reductions most often get wrong. Step 5 extends them, so reducing them
  here would fight that.
- **At PV and non-PV nodes alike.** At a PV node, reductions apply only
  to the null-window searches PVS already makes for non-first moves.

**How much: R = ⌊0.75 + ln(depth) · ln(move number) / 2.25⌋**, the
logarithmic table most engines use in some form. It's 1 for most
reductions at current game depths and reaches 2-3 for very late moves
at depth 7+. The reduced depth is clamped to at least 1, so a reduction
never drops a move straight into quiescence. The constants are untuned;
Week 15 or later can tune them. No history-based adjustment: that's a
second variable.

**Re-search ladder (the exactness of everything above this point):**
1. a reduced-depth null-window search;
2. if it beats alpha, the same move at full depth, null window;
3. if that beats alpha too and is below beta, the PVS full-window
   re-search, as now.

So a reduced move can only become best after a full-depth search agrees.

**Tests:**
- **The exact differential tests** run with LMR off.
- **Reduction and re-search counts** in bench: how many moves were
  reduced, and what share needed the full-depth re-search.
- **Tactical agreement:** the best move with LMR on vs. off at the same
  fixed depth on the bench positions. Disagreement is expected
  sometimes, and it's reported as a rate. Below ~70% gets checked by
  hand.
- **The mate tests** still pass with LMR on.
- **Planted bugs**, judged by these measurements and the bench node
  count (none can break an exact test):
  - no re-search after a reduced fail-high;
  - captures reduced too;
  - moves that give check reduced;
  - reduced while in check;
  - the first move reduced.

  The no-re-search bug should show up as a large drop in tactical
  agreement, not just in nodes. If it doesn't, the agreement test is too
  weak to judge the others.

**Predictions:**
- **Bench nodes (depth 5): −20 to −50%** on top of null move, more at
  depth 7. Most late quiet moves at depth 3-5 nodes get R = 1.
- **Re-search rate: under 15%** of reduced moves. Above that, ordering
  among quiet moves is worse than the cutoff stats suggest.
- **Elo: +20 to +60** on [0, 5]. It's the other big pruning gain after
  null move, but at today's depths most reductions are a single ply. If
  it's under +10, compare tactical agreement in lost games and check
  whether reductions are hiding quiet tactical moves (quiet threats,
  quiet defences), which the move-number rule can't tell apart.

## Reverse futility and futility pruning (Weeks 11-13, step 4)

Decided before writing the code.

**Two features, two SPRTs.** The roadmap lists them together because
both compare the static eval against the window near the leaves. They
prune in opposite directions, though, and either can help while the
other hurts. So, as for every eval term: reverse futility first (4a),
then futility on top (4b), each against the previous main.

**4a. Reverse futility pruning (static null move).** At a node whose
static eval is already far above beta, assume no reply can bring it
back below beta in the few plies left, and fail high without searching.
- **When:**
  - a non-PV node (null window);
  - not the root;
  - not in check;
  - depth ≤ 5;
  - beta not a mate score;
  - eval − 80 · depth ≥ beta.
- **Returns eval − 80 · depth**, not the raw eval: a fail-soft bound
  that stays honest about how sure it is.
- **The margin, 80 cp per ply,** is about the most the opponent can
  usually win back per ply of search without a capture sequence that
  quiescence would have seen anyway. Untuned, like every margin here.
- **No pawn-ending guard.** It isn't a "pass": the side to move still
  has its moves, and the bound is about material swings. Zugzwang hurts
  it much less than null move.

**4b. Futility pruning (frontier).** At a node whose static eval is so
far below alpha that a quiet move can't plausibly raise it enough, skip
the quiet moves and search only captures, promotions and checks.
- **When:**
  - a non-PV node;
  - not in check;
  - depth ≤ 2;
  - alpha not a mate score;
  - eval + margin ≤ alpha, with margin 150 at depth 1 and 300 at depth 2.
- **What's skipped:** quiet moves that don't give check, never the first
  move searched. A node never ends up with no move searched at all: if
  every move was pruned, it returns the static eval as an upper bound
  (fail low), since nothing it skipped was expected to reach alpha.
- **Margins:** a quiet move changes the eval mainly through PSTs and
  mobility, rarely by more than a pawn and a half in one move (150 cp).
  Two plies get double.

**Interaction with LMR and null move:** all of them act at non-PV nodes
near the leaves. Reverse futility fires before null move and is
cheaper (no search at all), so it will take over some of null move's
cutoffs at depth 3-5. That's expected, and the bench stats show the
null-move try count dropping. Futility skips moves LMR would only have
reduced.

**Tests (each):**
- **The exact differential tests** run with both off.
- **Firing counts** in bench (cutoffs for 4a, moves skipped for 4b).
- **Tactical agreement** with the feature on vs. off at fixed depth, on
  the bench positions and the 1,500 game positions.
- **The mate tests** still pass. With beta and alpha mate scores
  excluded, a mating attack can't be pruned away at the bound.
- **Planted bugs:**
  - in check allowed;
  - at PV nodes;
  - the margin sign flipped;
  - (4b) captures skipped too;
  - (4b) the "every move pruned" case returning −infinity.

  The last one should break the mate and stalemate scoring or bench.

**Predictions:**
- **4a:**
  - bench nodes −10 to −30%;
  - null-move tries down noticeably;
  - Elo +5 to +25.
- **4b:**
  - bench nodes −5 to −20%;
  - Elo 0 to +15, the smallest of the six: LMR already cuts most of what
    it would skip.
- **If 4b comes out flat or negative,** it's rejected and kept on a
  branch, like the eval terms that didn't pay.

## Check extensions (Weeks 11-13, step 5)

Decided before writing the code.

**What it does:** a move that gives check is searched one ply deeper
(the child gets `depth` instead of `depth − 1`). Checks are forcing,
with few replies, so the extra ply is cheap. They're also where the
horizon hides things: a mating net or a perpetual one ply past the
search depth. With LMR, null move and futility now trimming quiet lines
hard, this is the counterweight on the forcing ones.

**Decisions:**
- **Extend on giving check, in the move loop**, not on "being in check"
  at node entry. It's the same tree, but it keeps the depth-0 dispatch
  to quiescence unchanged: a check at the horizon gets a full ply of
  evasions in the main search (with the TT and move ordering) instead
  of quiescence's evasion search.
- **One ply per check, capped by ply < 2 × root depth.** Without a cap,
  a perpetual-check line never loses depth, and there's no repetition
  detection to end it. The cap bounds every line at twice the
  iteration's depth plus quiescence.
- **Every check is extended, losing ones included** (no SEE filter).
  That's the textbook version. A SEE filter is a second variable, and
  checks that hang a piece are cheap to refute anyway.
- **LMR already never reduces a check.** Extending them too means a
  check is never searched shallower than the nominal depth.

**Tests:**
- **The exact differential tests** with extensions off.
- **A mate the extension finds earlier:** a forced mate made of checks
  that isn't found at depth N without the extension and is found with
  it, at the same N. This is the feature's own correctness test. If it
  doesn't find the mate, the extension isn't happening.
- **The ply cap:** a perpetual-check position searched at depth 8
  finishes, with a node count bounded and reported. **Planted bug:**
  without the cap, the node count explodes or the search hits the ply
  limit.
- **Planted bugs:**
  - extend every move, not just checks;
  - extend two plies.

  Judged by bench and the mate test.

**Predictions:**
- **Bench nodes up 10-40%:** the extension spends nodes, it doesn't save
  them.
- **Elo +5 to +30.** Smaller than the pruning steps: it's paid for in
  depth. If it's negative, compare the depth reached; the extension may
  cost more plies than the tactics it finds are worth at 10+0.1.

## Aspiration windows (Weeks 11-13, step 6)

Decided before writing the code.

**What it does:** from depth 5, each iteration's root search starts
with a narrow window around the previous iteration's score instead of
(−∞, +∞). A narrow window cuts more, so a stable score is found more
cheaply. If the score falls outside the window, the root fails low or
high, and that side is widened and searched again.

**Decisions:**
- **Starts at depth 5.** Below that, scores swing a lot between
  iterations and the searches are cheap anyway.
- **Initial half-width δ = 25 cp.** On a fail low, alpha drops to
  score − δ (beta stays); on a fail high, beta rises to score + δ.
  Then δ doubles. Once δ passes 500, or the score is a mate score, that
  side goes to infinity. Each failure widens only the side that failed.
- **think() keeps only completed searches inside the window.** A
  fail-low or fail-high root result is a bound, not a value. Its PV
  isn't printed as the iteration's result, and if time runs out during a
  re-search, the previous completed iteration's move is played, as now.
- **Same in `iterativeDeepening()`**, so bench and the tests measure
  exactly what play uses.

**Exactness:** with every unsound feature off and no TT, a root search
whose score lands strictly inside its window returns the same value as a
full-window search. Fail-soft alpha-beta is exact inside the window. So
this is an exact feature, tested exactly:
- **New differential test:** `iterativeDeepening` with aspiration on
  vs. off, all unsound features off, no TT, depths 5-6 on the bench
  positions. Scores must be identical. That depth is needed because
  aspiration doesn't start until depth 5, so the existing depth 1-4
  tests never exercise it.
- **With the TT, it isn't exact,** and isn't claimed to be. Different
  windows leave different bounds in the table, and an entry from a
  deeper transposition can change a later result. That's the usual
  search instability, the reason the re-search loop exists.
- **Planted bugs:**
  - accepting a fail-high result as exact (no re-search);
  - widening the wrong side;
  - an off-by-one window that excludes the previous score itself.

**Predictions:**
- **Bench nodes −5 to −15%.**
- **Re-searches** on 5-15% of iterations at depth 5+.
- **Elo +5 to +20.** It's usually a modest gain, and smaller still when
  null move and LMR already make most root moves cheap.

## Evaluation (Weeks 9-10): sources, order, and how an eval gets tested

Decided before writing the code.

**Piece-square tables come from PeSTO, copied, not hand-guessed or typed
from memory.** These are Ronald Friederich's Texel-tuned tables from his
engines RofChade and PeSTO. They were taken from the reference code on
the Chess Programming Wiki page "PeSTO's Evaluation Function"
(https://www.chessprogramming.org/PeSTO%27s_Evaluation_Function, itself
from Pawel Koziol's port into TSCP). The page was downloaded on
2026-10-02 and the tables extracted by script, not retyped: 768 numbers
are too many to trust to transcription. `engine/src/pst_tables.h` says
where they came from. Guessing values would mostly reinvent ones that
Texel tuning (Week 15) will retune anyway.
- **Orientation:** PeSTO's tables run from a8 (index 0) to h1. On this
  board a1 = 0, so a white piece on square s reads entry s^56, and a black
  piece on s reads entry s.

**Material stays as it is** (100/320/330/500/900); only the PST *deltas*
are added. PeSTO's own material values (82/337/365/477/1025 middlegame)
were tuned together with its tables. Swapping them in now would bundle a
material change into the PST step, so a result couldn't be attributed.
Material gets retuned as a whole in Week 15.

**Order, one SPRT each:**
1. Middlegame PSTs alone, used at every stage of the game.
2. Tapered eval: add the endgame tables and blend them by game phase,
   using PeSTO's phase weights (minor 1, rook 2, queen 4; 24 = all
   pieces on).
3. Then pawn structure (with its pawn hash), king safety and mobility,
   the bishop pair, and rooks on open files.

Splitting 1 from 2 is what lets the blend itself be measured. Without
it, the PST SPRT would really be testing "PSTs plus tapering".

**Testing an eval: judgments, not an oracle.** Search features had a
reference to match exactly, because they must not change the answer.
An eval change exists *to* change the answer, so there's nothing to
match. Two kinds of check replace it:
1. **Colour-mirror symmetry, which is exact.** Mirror the board top to
   bottom, swap the colours, and give the move to the other side. The
   eval from the side to move's view must be *identical*, for every
   position. This catches the classic PST bug of a table read from the
   wrong side, and any term that treats the colours differently. It runs
   on all bench positions and their mirrors, so any asymmetric term
   added later fails at once.
2. **Textbook judgments: sign and rough size, not exact values.** These
   are positions with a known right answer:
   - a knight in the centre is better than one in the corner;
   - a pawn on the 7th is worth more than one on the 2nd;
   - in the middlegame the king belongs on its back rank, in the
     endgame in the centre;
   - later: a bishop pair, an isolated pawn, a passed pawn on the 6th.

   The tests assert direction and a sensible range, so retuning (Week
   15) won't break them, while a sign error or a factor-of-ten mistake
   will.

**Tests that assumed material-only eval change, deliberately.** The
step-2 horizon test asserts exact material scores (700, 400, ...). With
PSTs, deeper searches find small positional differences, so it becomes:
"with quiescence the score stays within a pawn of the material outcome
at every depth; without it, it swings by at least a pawn". That is still
the horizon effect it tests, at the resolution the new eval allows.

## Pawn structure and the pawn hash table (Weeks 9-10)

Decided before writing the code.

**Pawn hash: keyed on the pawns alone, and collision-free by
construction.** A pawn-structure score depends only on where the pawns
are, and pawns move far less often than everything else, so one score
serves thousands of positions. Each entry stores **both pawn bitboards
themselves** (white and black), plus the middlegame and endgame score.
- **Probes:** the index is a hash of the two bitboards, but a probe hits
  only on an *exact match of both*. Unlike the main TT, a wrong hit is
  impossible, not just unlikely. That's 24 bytes per entry instead of
  ~12; at 16,384 entries (384 KB) it doesn't matter.
- **Empty slots:** a zero-initialized entry (both bitboards 0, score 0)
  is itself correct: it's the entry for "no pawns at all", whose
  structure score is 0. So empty slots need no flag.
- **Lifetime:** always-replace, never cleared. Entries can't go stale,
  because the score is a pure function of the key.
- **Contents rule:** only terms that depend on nothing but the pawns go
  in. Doubled, isolated and passed pawns qualify. A king-shelter term
  (later) depends on the king's square, so it stays outside the table,
  or the king squares become part of the key.
- **Ownership:** one table, owned by the eval module. The search is
  single-threaded. A multi-threaded search would need one per thread.

**Correctness check:** cached must equal from-scratch. This is the same
pattern as incremental Zobrist vs. a full recompute, applied to a
different cache. The eval can run with the table bypassed. The test
compares cached and uncached evals:
- on every position in a depth-2 tree under each bench position, with a
  realistic table and with a 4-entry table that forces constant
  overwrites;
- it also asserts that the table was actually hit, and actually
  overwritten, so the test can't pass by never using the cache.

**Every pawn term is tapered:** a middlegame and an endgame value,
blended by the same phase as the PSTs. This matters most for passed
pawns, which are often decisive in endgames and nearly irrelevant in a
crowded middlegame. Their endgame value is much larger, so the phase
does the scaling. A flat bonus would be a bug.

**Starting values are conventional, not tuned:** penalties and bonuses
of the size classic engines use (around 10-20 cp for doubled and
isolated pawns; passed pawns growing with rank to well over 100 cp in
the endgame). They are deliberately simple. Week 15's Texel tuning
retunes them, along with everything else. Each term gets its own SPRT,
and a failed one is logged, not tweaked until it passes. Overlap with
the PSTs is expected: PeSTO's pawn tables already reward advanced pawns
somewhat. Measuring the term on top of them is exactly what the SPRT is
for.

**Order:** pawn hash, then doubled, then isolated, then passed, each its
own commit and SPRT. The hash ships with the first term, since with no
terms its score is identically zero and there's nothing to cache yet.
The judgment tests follow the PST pattern: sign and ordering, not exact
values. Mirror symmetry covers every new term automatically.

## King safety: two terms, shield first; no cache

Decided before writing the code (Weeks 9-10).

**Two terms, two SPRTs.** The static part and the dynamic part are
different levels of complexity, so they're split, like doubled /
isolated / passed were:
1. **Pawn shield (structure only).**
   - **Files:** the king's file and the two adjacent ones (one at the
     edge).
   - **Pawns:** the side's own pawns one or two squares in front of the
     *king* (relative to the king's square, so it still means something
     if the king has left the back rank).
   - **Penalty per file:** none for a pawn one square ahead, −10 if it's
     two squares ahead (pushed), −25 if neither (missing).
   - **Only for a king on a wing (files a-c or f-h).** This amendment
     was found while implementing, before any code ran. A king still on
     e1 would otherwise count d2/e2/f2 as its shield, so 1.e4 or 1.d4
     would cost the mover 25 cp. That fights the PST's reward for central
     pawns, for a king that will castle anyway. Whether a central king
     should castle is the king PST's job; the shield measures a castled
     king's cover.
   - **Outcome: rejected (−18.7 Elo), because of this amendment.** "A
     centre king scores 0" made the d/e files a cliff. A castled king
     with a damaged shield could shed a 25-75 cp penalty by stepping back
     to e1/d1, and the engine did: after castling its king stood on d/e
     twice as often, and it got mated about 25% more in the transition
     (docs/LOG.md). Any next version must be continuous across files,
     for example scoring a central king's shield too, but only once it
     has castled or lost the right to. It gets a new design note and its
     own SPRT. Lesson: a fix that adds a discontinuity to the eval hands
     the search an exploit, and tests written from the same
     specification can't see it.
2. **Attackers on the king zone (dynamic, later).** The zone is the
   king's square and its neighbours. Each enemy piece attacking the zone
   adds weight by type (knight 2, bishop 2, rook 3, queen 5; pawns not
   yet). The penalty grows *non-linearly* with total weight: one attacker
   costs little, several together a lot.

**Both are middlegame-only (endgame value 0)**, so the tapered blend
turns them off as material comes off. This deliberately avoids a fight.
In the endgame the king PST rewards a centralized king, and a shield term
active there would reward the opposite at exactly the phases where
tapering should be doing clean work. Two real effects cancelling each
other would look just like "no effect" in an SPRT.

**No cache, and a number that would change that.** Neither term can go
in the pawn hash: the shield depends on the king's square, and the
attacker term on every piece. A cache keyed on pawns plus king squares
isn't worth it either. Kings move often, so the key wouldn't repeat
enough; a cache only pays when its key is stable. Both terms are cheap
without one:
- the shield is a few bit operations per side;
- the attacker term is about one magic lookup per enemy piece.

**Revisit trigger:** if a term costs more than 3% of bench nodes/second,
this decision gets reopened before its SPRT.

**Testing:**
- **Definitions** are tested directly on exposed functions (like
  `passedPawns`): intact vs. pushed vs. missing, edge files, Black's
  direction, a king off its back rank.
- **Eval-level judgments** use position pairs where everything else is
  held constant, or where the leftover PST/pawn differences are computed
  and stated in the test, as in the passed-pawn phase check.
- **Phase check:** each term fades to zero as material comes off.
- **Curve shape** (attacker term): it's the first term whose *shape*
  matters, not just sign and size. So it gets a table across attacker
  count (1, 2, 3, 4 attackers of mixed types) asserting that the penalty
  *accelerates*.
- **Mirror symmetry** as always.

**Expectation:** anywhere from flat to substantial. Unlike the pawn
terms, this is understanding the eval doesn't have at all yet. PSTs
reward castling but know nothing about an exposed king about to be
attacked. The mechanism check decides the story:
- how often each engine's middlegame shield is damaged;
- how often it pushes its own shield pawns;
- how often it gets mated, and at what phase.

## Timed-match preconditions

Every SPRT, pilot and timed diagnostic match depends on the machine
running at a steady speed for the whole run. A slowed machine doesn't
lose games on time; it plays shallower. Both engines are affected, so
the result mixes two conditions and means neither. That happened
(docs/LOG.md): a 4,000-game run lost over a ply of depth from game
~1,500 on, with 0 time losses.

**Preconditions, all enforced or checked by `tools/sprt.sh`:**
1. **On AC power:** refuses to start on battery (`1ef82fc`).
2. **Kept awake:** a keep-awake helper. It can't stop a closed lid, so
   keep the lid open.
3. **Power scheme "Performance", not the vendor's "Silent"**, which was
   active and caps fan speed. Set once with
   `powercfg /setactive 27fa6203-3987-4dcc-918d-748559d549ec`. Physical
   cooling: laptop raised, fan profile up.
4. **Concurrency 8, chosen by a sustained-load test, not by core count**
   (`tools/thermal_test.py`: N engines looping bench, nodes/second per
   minute, after the cooling changes):

   | Threads | Result |
   |---|---|
   | 20 (old default) | The throttled run above: depth fell from ~6.3 to ~5.2 plies mid-run. |
   | 12 | 100-105% of minute 1 for 11 minutes, then a cliff: **67-76%** from minute 14 to 20. Fails. |
   | 14 | Not run: pointless once 12 failed. |
   | 8 | 30 minutes (longer than planned, for margin past 12's cliff): 99-112% for 12 minutes, then a stable 126-129% plateau (a background load ending, not throttling), with one 2-minute dip to 105-108% that recovered. Holds. |

   Per-engine speed was about the same at 8 and 12 threads (~1.2-1.5M
   vs. ~2.06M alone), so the processor's all-core clock is capped either
   way. 12 would have more throughput, if only it lasted. 8 makes each
   SPRT take about 2.5x longer in wall time than 20: the price of results
   that mean what they say on this machine.
5. **Throttling guard, mid-run:** the base engine's own nodes/second in
   the match games, from per-move node counts in the PGN
   (`tools/match_nps.py`).
   - **Baseline:** taken after about **10 minutes of load**
     (`SPRT_WARMUP_S`, default 600), over the last 50 games finished by
     then. Then a sample every 500 games over the latest 500.
   - **Abort:** the match is stopped and marked invalid after **two
     consecutive** samples more than 10% below the baseline. One low
     sample isn't enough, because the 8-thread test showed a 2-minute
     ~16% dip that recovered. A real throttle stays down (12 threads:
     7+ minutes).
   - **Why in-game, not a bench:** a separate `bench` run under load
     measured which core it landed on (hybrid CPU) and stopped a healthy
     match (docs/LOG.md, PVS).
   - **Why a warmed-up baseline:** sustained speed on this laptop is about
     60-75% of cool speed. In Weeks 11-13, every match ran at full speed
     for about 7 minutes and then settled lower. A cool-machine baseline
     stopped every long match and protected nothing. The guard is there
     to catch a change *from* the sustained speed (a power plan switch, a
     background load, a deeper throttle), not the normal warm-up.
   - **The power plan is checked every 20 s** during a match. ASUS
     Armoury Crate switches it to Silent on its own.
   - **All power preconditions (`tools/power_check.ps1`)** are checked
     before the match, which refuses to start if any fails, and again at
     every guard sample, which stops the match:
     - on AC power;
     - Windows plan Performance;
     - **Armoury Crate in Performance mode:** `ThrottleModeOnAC = 2`
       under `HKLM\SOFTWARE\ASUS\Armoury Crate Service\ThrottlePlugin\ROG ATKStatus`.
       Here 1 = Silent and 2 = Performance, a mapping read from Armoury's
       own service log (docs/LOG.md, repetition SPRT);
     - **lid open, by proxy:** the internal panel is an active display.
       There is no lid sensor readable without administrator rights.
6. **After the match:** time losses counted, and average depth per
   500-game block reported, flagging any block more than 0.5 ply below
   the first (`tools/depth_by_block.py`).

**Opening book:** `tools/openings_balanced.epd` (500 independent
positions, design effect 1.18) is the default; the 30-line book had a
design effect of 3-8.

## Rooks on open files (Weeks 9-10)

Decided before writing the code, from two measurements on current
`main`'s games (the bishop-pair SPRT, docs/LOG.md).

**What mobility already counts, measured (the double-counting
question).** Mobility scores a rook by its usable squares, and an open
file usually means more of them. Across 10,636 rooks in 3,500 real
positions (phase ≥ 5):
- **Correlation:** file status (open/half-open/closed) correlates with
  the rook mobility score at **r = 0.63, r² = 0.39**.
- **Mean rook mobility score:** open +2.9, half-open −1.6, closed −7.0.
  So mobility already pays an open-file rook about 10 cp more than a
  closed one (middlegame).
- **So, overlap but not duplication:** 61% of the file signal is
  information mobility doesn't carry. That's mostly *control of the file
  regardless of what currently blocks it*: a rook behind its own knight
  on an open file has few usable squares, but owns the file once the
  knight moves.

**The gap, measured (the bishop-pair lesson: check the base engine's
games first).** Main's rooks stand on open files 19.5% of the time,
half-open 16.1%, closed 64.4%. An open file exists in 60.7% of
positions, and in **49.9%** of those none of its rooks is on it. Both
rooks share an open or half-open file in 2.2% of positions. Mobility's
roughly 10 cp evidently doesn't pull rooks to open files much.

**Definition (v1):** per rook, by the file it stands on.
- **Open** (no pawns): middlegame 20, endgame 10.
- **Half-open** (no own pawn, an enemy pawn): middlegame 10, endgame 5.
- **Closed** (an own pawn): 0.

Tapered, middlegame-weighted: file control matters most while there are
pieces to fight for the file and pawns to attack along it. The values
are conventional and untuned (Week 15), sized as an addition to the
~10 cp mobility already pays (open vs. closed totals ~30 middlegame).

**Deliberate scope limits,** each a candidate later term with its own
SPRT, not bundled:
- doubled rooks on one open file (2.2% today);
- a half-open file pointing at the enemy king;
- a rook on the 7th rank.

**Discontinuity, stated:** file status flips when a pawn leaves or
arrives on the file (a pawn trade or capture), so the bonus steps by up
to 20. That's intended, since it prices a real change, but it creates
an incentive to open files with pawn trades. Watched below.

**Interaction with mobility (and the bishop pair):** this term is
deliberately *about files*, not squares. The correlation above is the
recorded baseline. The term must also give its bonus in the case
mobility can't see, a rook behind its own piece on an open file, which a
test checks. The bishop pair is untouched (composition, not lines).

**Tests:** definition per file status for both colours and two rooks;
the blocked-rook case (bonus present, mobility low); the taper; mirror
symmetry; planted bugs (half-open judged by the wrong side's pawns, an
untapered bonus).

**Pre-SPRT pilot (behaviour only):**
- rook file distribution;
- unused open files;
- doubled rooks;
- pawn trades per game (the file-opening incentive);
- the standard transition-boundary comparison.

**Prediction:** small to moderate, 5-15 Elo. Unlike the bishop pair,
the eval already partly knows this (mobility, r² 0.39), so it's a
refinement with a measured gap, not a missing category. Expected:
- open-file usage up clearly;
- the "open file unused" rate down from about 50%;
- possibly more pawn trades.

## Bishop pair (Weeks 9-10)

Decided before writing the code.

**Definition:** a side has the pair when it has a bishop on a light
square *and* a bishop on a dark square. Two bishops on the same colour
(after an underpromotion) don't count. It's a bonus, once per side.

**Phase: tapered, middlegame 25 / endgame 50.** The pair is known to be
worth more as the board opens and pieces come off (two long-range pieces
covering both colours, with fewer pieces to block them or trade one
off). That's the same convention as every term since tapering, doubled
and isolated pawns included (−10/−20). The values are conventional and
untuned: Week 15 retunes both numbers with everything else.

**Deliberate scope limits:**
- **No pawn-count scaling** ("worth more with fewer pawns"). A real
  effect, but a second variable. The phase already captures much of it,
  and Week 15 can test it.
- **No dependence on open lines.** The pair is about material
  composition, not where the bishops stand. Open diagonals are already
  rewarded per bishop by mobility.

**The one discontinuity, stated (as for shield v2's castling-rights
step):** the bonus is all-or-nothing, so trading a bishop drops it at
once. That's intended, since it prices a real loss. But it's an
incentive the search can lean on: keeping the pair at a cost, e.g.
avoiding a good bishop-for-knight trade, or giving up something else to
dodge a forced bishop trade. Watched in the mechanism check below.

**Interaction with rooks on open files (the next term):**
- **They share a theme, open lines, but not a definition.** This term
  doesn't look at lines at all, and the rook term will.
- **The real overlap for both is mobility.** A rook on an open file
  already scores more rook mobility, and two bishops on open diagonals
  already score bishop mobility. So the rook term's design note must
  address double-counting against rook mobility. This term avoids it by
  construction (composition, not lines).
- **Separate SPRTs and separate mechanism checks**, as for every term.
  Any interaction between the two shows up as the second one's result
  being measured on top of the first.

**Cost:** two masked popcounts per side (bishops ∩ light squares,
bishops ∩ dark squares). No cache needed. Same 3% trigger, not expected
to fire.

**Tests:**
- **Definition:** pair, same-colour pair, one bishop, three bishops,
  Black.
- **Taper:** the endgame value is twice the middlegame value, and the
  blended contribution falls from 50 to 25 as material comes on, checked
  on the term's own score.
- **Mirror symmetry**, as always.
- **Eval-level judgment:** the pair against bishop and knight in an open
  endgame, with the PST and mobility differences stated rather than
  assumed away. A bishop-vs-knight swap changes both, so the judgment
  checks the sign and rough size, not an exact amount.

**Mechanism checks (pilot and SPRT games):**
- how often each engine still has the pair when the game leaves the
  middlegame;
- how often it gives a bishop for a knight (trades where its bishop
  captures or is captured by a knight, net);
- the standard transition-boundary comparison.

**Prediction:** small and positive, single digits to low teens, like
mobility rather than PST. If it lands flat, the first thing to check is
whether the pair-retention incentive cost more than it gained (bishop
trades avoided in positions where trading was right).

## Mobility (Weeks 9-10)

Decided before writing the code, after the three king-safety rejections
and the transition-boundary test (docs/LOG.md).

**Definition:** for each knight, bishop, rook and queen, count the
squares it attacks (real occupancy, through the existing lookups) that
are neither occupied by its own pieces nor attacked by an enemy pawn,
i.e. squares it could use without walking into a pawn capture. The score
is *linear* in that count, per piece type, centred on a typical count so
an average position scores about 0 (material and PST stay in scale):

| Piece | Centre | Middlegame per square | Endgame per square |
|---|---|---|---|
| Knight | 4 | 4 | 4 |
| Bishop | 6 | 5 | 5 |
| Rook | 7 | 2 | 4 |
| Queen | 13 | 1 | 2 |

These are conventional starting values, untuned (Week 15). Rooks gain
from mobility more in the endgame. The queen's weight is small on
purpose: queen mobility rewards early queen sorties.

**Continuity:** linear, no thresholds, no caps, one count per square. A
piece gaining one square always changes the score by the same amount.
There's no zone or window to have an edge effect; a piece on the edge
just attacks fewer squares, which is the real thing being measured.

**Both phases**, unlike the king terms. Mobility matters in endgames
too, so there's no middlegame-only fade, the property that made the king
terms' cost land in the transition.

**Cost, predicted before measuring:** about one attack lookup per piece
for both sides, plus one enemy-pawn attack mask per side, at every
evaluated node. That's similar to the attacker experiment (−11.6%), so
**the 3% trigger is expected to fire.** It would be resolved the same
way: the most efficient exact implementation first, then accept and let
the timed SPRT charge it. Because the attacker term showed how much
speed is worth here, the **fixed-depth and time-odds matches are planned
for this term from the start, whatever the SPRT says**, so its judgment
and its cost are both measured.

**The trigger fired, as predicted, and was resolved before the SPRT:**
- **Cost:** −8.4% nodes/second on bench; on real middlegames −6.9% with
  the same node counts (mobility doesn't grow the tree, unlike the
  attacker term's +8%).
- **Decision: accept.** This is already the efficient exact form (one
  lookup per piece, one pawn mask per side; nothing to share or cache).
  The timed SPRT charges the cost, and the planned fixed-depth and
  time-odds matches separate judgment from it.

**Prediction about the passivity finding** (written before the SPRT so
the result can be checked against it):
- **Mostly counteracts it.** Mobility rewards exactly what v2 lacked:
  active, central pieces with open lines. Expected: more central pieces
  and higher mobility *before* the transition boundary than main, and
  fewer losses from level transitions.
- **Pawn advancement:** expected up somewhat, but only indirectly, where
  a pawn move opens a line for a piece. Mobility doesn't reward pawns for
  being advanced.
- **What it could compound instead, unrelated to passivity:**
  1. *Early queen activity*: queen moves in the opening trade
     development for mobility. Watched as the queen's share of moves in
     the first 20 plies.
  2. *Opening lines near its own king*: mobility counts open lines for
     either side's pieces, and its own king's cover isn't valued (king
     safety is paused). Watched as mates by phase.
  3. *Speed*, the likeliest of the three to matter, per the cost
     prediction above.

**Pre-SPRT checks:**
- **Definition:** counts on hand-made boards; own pieces and
  enemy-pawn-attacked squares excluded; sliders blocked.
- **Linearity:** one extra square changes the score by exactly the
  weight.
- **Phase:** the rook's endgame weight shows up as the phase falls.
- **Mirror symmetry**, as always.
- **Cost trigger.**
- **A 200-game pilot** (behaviour only) with the standard checks:
  - the transition-boundary comparison (mobility, pawn rank, piece
    centralization before and after);
  - castling rate and timing;
  - queen share in the first 20 plies;
  - mates by phase.

## King safety 1, v2: a continuous pawn shield

Decided before writing the code, after shield v1 (cliff at the d/e files)
and the attacker term (cost) were both rejected. See docs/LOG.md.

**Per-file scoring, unchanged from v1:** for the king's file and the
adjacent ones, nothing for an own pawn one square in front of the king,
−10 for one two squares in front (pushed), −25 for neither (missing).
Middlegame only.

**Continuous across files: no exemption for any file.** v1 scored a
centre king as 0, and the engine walked its castled king back to the
d/e files to escape the penalty. v2 scores the shield wherever the king
stands, so stepping to another file changes the score only through the
pawns actually in front of the new square.

**The window is three files, clamped inside the board** (added before
the SPRT, found by the pre-SPRT destination check). The first build used
the king's file and its neighbours, so an edge king had a 2-file window.
On 1,500 recent positions the engine then took its king to the a/h file
3x as often as main (12 vs. 4). In nearly every such case, from g1/g8
with a missing f-pawn, the step dropped the f-file from the count: +25
by definition, safer or not. That's the same family as the attacker
term's zone-size bias. Now an edge king uses its neighbour's window (h1
→ f/g/h, like g1), so Kg1-h1 can't change the shield. Continuity holds,
since the edge file shares the next file's window.

**The gate, defined so castling itself causes no jump:**
- **With castling rights still held,** the shield is the *best* of the
  current square's shield and the shield on each castled square still
  available (g1/c1 for White, g8/c8 for Black). That's the cover the king
  can still reach.
- **With no rights left** (castled, or lost by moving the king or rooks),
  it's the current square's shield.
- **Why:** a gate that switched the shield on only once rights were gone
  would drop the eval by up to 75 cp at the moment of castling into a
  damaged shield, rewarding the engine for keeping its rights instead of
  castling. With the "best reachable" rule, castling to g1 scores the
  same before and after the move: g1's shield was already counted.
- **This also keeps v1's fix:** a king on e1 with its rights is scored by
  the best of e1, g1 and c1. 1.e4 only costs anything if the castled
  squares are damaged too.

**The one remaining step, stated.** Losing castling rights *without*
castling (moving the king or a rook) drops the score from "best
reachable" to "current square", by at most 75 cp. That's deliberate: it
prices the real loss of a safe square. It's exactly the kind of number
the checks below watch.

**Tests:**
- **Definition:** all files including d/e; edge kings; Black; a king off
  its back rank; the gate (rights held, rights lost, one side's rights
  only).
- **Continuity across files:** a king walked along the back rank with
  fixed pawns; every one-file step changes the score by at most what the
  files entering and leaving the 3-file window account for. There's no
  extra jump at the c/d or e/f boundaries.
- **Castling is neutral:** for a position where castling is legal, the
  shield score before and after the castling move is equal whenever the
  castled square was the best one.
- **Phase fade and mirror symmetry**, as for every term.

**Castling rate and timing, now a standard check for every king-related
term** (the review's addition, like mirror symmetry and phase fade after
the PSTs). Both rejected king terms moved it (v1: the king back on the
centre files; attacker term: castled 77.5% vs. 83.1%), and neither had it
as a tracked metric until after the fact.
- **Before the SPRT:** a 200-game pilot match against main, used only for
  behaviour, never for the verdict. Per engine:
  - share of games castled;
  - the move number of castling (median and quartiles);
  - kingside vs. queenside;
  - share of middlegame time with the king on the centre files after
    castling or losing its rights;
  - plus the fixed-depth king-destination check on the 400 and 1,500
    position sets.

  A clear shift (castling rate or median castling move changing by
  more than a few points, or more central-king time) blocks the SPRT
  until it's explained.
- **After the SPRT,** whatever the result: the same metrics on the SPRT's
  games, plus mates by phase.

**Cost:** a few bit operations per side, up to three shield evaluations
with rights held. Same 3% nps trigger as before.
- **It fired:** −4.8% for the first per-file implementation. Rewritten
  with file bitmasks and skipped at phase 0 (identical results), it
  measured −2.7% and then −3.4% (six alternating runs) on AC power.
- **Decision before the SPRT: accept.** The term is already three
  popcounts plus at most two extra shield evaluations while castling
  rights are held. A cache would need the king squares, pawns and
  castling rights in its key, which is unstable. The fixed-time SPRT
  charges the cost. If the term fails, the fixed-depth and time-odds
  matches separate judgment from speed, as for the attacker term.

## King safety 2: attackers on the king zone -- continuous by construction

Decided before writing the code, after shield v1 was rejected for a
cliff in its own definition (see the shield entry above and docs/LOG.md).

**Definition:**
- **King zone:** the king's square plus its neighbours. That's 9 squares
  in the middle of the board, 6 on an edge, 4 in a corner.
- **Attack weight:** every enemy knight, bishop, rook and queen that
  attacks at least one zone square (real occupancy, through the existing
  attack lookups) adds its weight once: knight 2, bishop 2, rook 3,
  queen 5. Pawns and the king don't count yet.
- **Penalty, middlegame only:** −(3 × w²) / 2, where w is the total
  weight, capped at w = 16. One knight costs 6, a queen 37, Q+N 73,
  Q+R+N 150. Several attackers cost far more than the sum of each alone,
  which is the shape of a real mating attack.

**Continuity, checked rather than assumed** (the review's point, after
shield v1):
- **No threshold:** the penalty is a single quadratic from w = 0. It
  doesn't switch on at some minimum attacker count. Integer arithmetic is
  exact (3w² is even only when w is, so the division truncates the same
  way for both colours); the colour-mirror test covers that.
- **One kink, stated:** the cap at w = 16 makes the curve flat beyond it.
  That's a kink, not a jump, and it's far beyond normal play (16 = two
  queens, a rook and a minor piece aimed at one king).
- **Zone size, the edge bias, removed by definition.** A raw count favours
  an edge king (6 zone squares) or a corner king (4) just because there's
  less zone to attack, the same family of bug as the shield's file cliff.
  So the weight is scaled to a full 9-square zone: w × 9 / zone size,
  computed in integers before squaring. An edge king isn't "safer" for
  being on the edge.
- **Curve-shape test:** the penalty table across w is tested for
  *smoothness*, not just monotonicity. Every step is larger than the one
  before (strictly convex), and no step is more than twice the previous
  one, so there's no jump. At eval level: 1, 2, 3, 4 attackers of mixed
  types against a castled king, with the penalty asserted to accelerate.

**Where the king goes, checked before the SPRT** (the review's second
point, and the check that found shield v1's flaw, made routine):
- Fixed depth on the 400 real-game positions, base vs. new: when the
  engine plays a king move in the middlegame, where does the king go (back
  rank / higher; edge / wing / centre files)? A shift toward the edge or
  the centre without a matching drop in attacks is a red flag that blocks
  the SPRT.
- **After the SPRT, whatever the result, from the games:** where each
  engine's king spends the middlegame (edge, wing, centre; back ranks or
  not), and mates by phase, as for the shield.

**No cache**, for the same reason as the shield: it depends on every
piece. Same 3% nps revisit trigger.

**The trigger fired, and was resolved before the SPRT's verdict:**
- **First implementation:** −28.5% nodes/second. Rewritten from
  per-zone-square `attackersTo()` scans to one attack lookup per enemy
  piece, plus skipping the term at phase 0: identical results (same
  bench node count), −11.6%. Still over 3%.
- **A term-specific cache, re-examined:** the term reads the king's
  square, every enemy N/B/R/Q square, and the occupancy along every
  slider line into the zone, pawns included as blockers. An exact key is
  essentially the whole position, i.e. the main TT again. A coarse key
  (king squares plus nearby occupancy) would be *unsound*: a rook on a
  distant open file changes the answer without touching anything near
  the king, and a cache that can return a wrong score is what the pawn
  hash was designed never to do.
- **A whole-eval cache keyed on the full Zobrist hash** is the sound
  version. But it caches every term, so it's a separate experiment with
  its own SPRT, not part of this one.
- **A smaller zone** changes the definition, not just the speed. It
  would need the smoothness, acceleration and destination checks redone,
  so it's a candidate v2 if this fails on cost.
- **Decision: accept −11.6% as this term's inherent cost.** The
  fixed-time SPRT measures the term net of it. If the term fails, a
  fixed-depth match separates "wrong" from "too slow", as for SEE.

**Expectation:** anywhere from flat to substantial. The verdict waits for
both destination checks.

## Passed pawns: rank-based only, phase-scaled, verified before the SPRT

Decided before writing the code (Weeks 9-10, pawn structure 3).

**Definition:** a pawn is passed when no enemy pawn stands ahead of it on
its own file or either adjacent file. Enemy pawns beside or behind it
don't count.

**Bonus:** by the pawn's rank counted from its own side (2nd through
7th), growing steeply. Conventional starting values, untuned (Week 15):

| Rank (own side) | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|
| Middlegame | 5 | 10 | 15 | 25 | 40 | 60 |
| Endgame | 10 | 20 | 35 | 60 | 100 | 150 |

The endgame column is what matters: a passed pawn is often decisive with
the pieces gone and nearly irrelevant in a crowded middlegame. So it's
tapered like every other term, and this time the taper is the point.

**Deliberate scope limit: no king distance.** Whether a passed pawn is
actually dangerous depends a lot on whether the defending king can catch
it ("the square of the pawn"), whether it's blocked by a piece, and
whether it's supported. None of that is in this term. It's a rank bonus,
nothing else, and it depends only on pawns, so it lives in the pawn hash.
King-distance logic needs the kings' squares, so it would sit outside
the pawn hash. It's a separate, later term, not an oversight here. The
judgment tests are written so they don't need that reasoning: kings are
placed where they don't decide anything.

**Verify the phase scaling before trusting the SPRT.** A passed-pawn term
whose phase scaling were broken would show the same signature as the
isolated-pawn term (behaviour changes, Elo flat). Here that would be a
bug, not a tuning question. So before the SPRT, an eval-level check like
the king test: the same white passed pawn on e5, in otherwise symmetric
positions from all pieces (phase 24) down to bare kings (phase 0).
Compare "the pawn is passed" (a black pawn on h7) with "it isn't" (a
black pawn on d7, ahead on an adjacent file); everything else is equal.
The difference must rise steadily as material comes off, from about the
middlegame bonus to about the endgame bonus.

**Expectation:** by the pattern of the last two terms, a correct passed
pawn term can still land flat at untuned weights. A flat result gets
read mechanism-first (does the engine now push and value passers?),
magnitude later, in Week 15.

## Transposition table: entry layout and replacement policy

Decided before writing the code (Weeks 7-8).

**Entry, 16 bytes:** the full 64-bit Zobrist key, the best move (16
bits), the score (16 bits), the depth searched (8 bits), and the bound
type (exact, lower or upper; 8 bits). A 16-byte entry holds the full key
at no extra cost: the key, move, score, depth and bound come to 14 bytes,
and alignment pads that to 16 anyway. Storing only part of the key saves
space only when entries are packed into multi-entry buckets, which is its
own later optimization. With the full key, a false hit needs two
positions with identical 64-bit keys, about 1 in 2^64 per probe. So a
"collision" in the stats means the slot held a *different* position,
which is detected and treated as a miss.

64 MB = 4,194,304 entries (a power of two, so the index is `key & mask`).

**Replacement policy: always replace.** Every store overwrites whatever
is in its slot. The alternative, replace only if the new entry is at
least as deep (with an age field so stale deep entries eventually go), keeps
valuable deep entries around longer. But it's more bookkeeping, and it
answers a different question: *how* to manage the table, not whether a
table helps at all. Always-replace is the simplest correct policy and
favors recent positions, which are the ones the search is most likely to
revisit. Its known weakness is evicting a deep entry for a shallow one.
So replace-if-deeper will be SPRT-tested as its own experiment, against
this baseline, rather than mixed into the question "does a TT help?"

One refinement inside always-replace: a fail-low node (every move failed
to raise alpha) has no meaningful best move, since in a fail-soft search
its "best" is just the least-bad upper bound. Such a store saves no move,
and if the slot already holds the *same* position, its old move is kept.
Otherwise a fail-low re-search would wipe out a perfectly good hash
move.

**Use at a node** (depth 1 or more; leaves just evaluate):
- A hit with stored depth >= remaining depth can end the node: an exact
  score always, a lower bound if it is >= beta, an upper bound if it is
  <= alpha. Never at the root, which always searches its moves so it
  always has a move to play.
- Otherwise the stored move is tried first. The previous iteration's PV
  move, when on the PV, still goes first. At PV nodes the two are almost
  always the same move.

**Why exact-match differential testing still works (at depths 1-4).** A
deeper entry reused at a shallower need gives a *different* (usually
better-informed) score than a fixed-depth search. So in general, a TT
search doesn't return exactly the fixed-depth score. That can only
happen when the same position occurs at two different plies of one
search (same ply means same remaining depth). Returning to a position requires both sides to move away and
back, so the two plies are at least 4 apart. At root depth <= 4, the later
occurrence is a leaf, which never probes. So at depths 1-4, every usable
hit has exactly the depth needed, and the score must match
`negamaxReference` exactly, just as without a TT. At depth 5+ it
legitimately may not. The same argument covers iterative deepening:
entries left by iteration d-1 are one ply too shallow to be reused at
the same ply in iteration d.

**Mate scores are stored relative to the node, not the root.** A search
scores "mated at ply p" as `-(MATE_SCORE - p)`, counted from the root.
The same position reached at a different ply, or searched later from a
new root, is a different distance from *that* root. On store, a mate
score is shifted by the node's ply so it means "mate k plies from this
node". On load, it's shifted back by the probing node's ply. Non-mate
scores don't depend on ply and pass through unchanged.

**Lifetime:** the table persists across moves within a game (entries
from the previous move's search are exactly the subtree the next search
starts in) and is cleared on `ucinewgame`. Like the history table on the
experiment branch, it is owned by the UCI loop and passed into `think()`.
The search itself carries no hidden state from one call to the next, and
a test can hand it a fresh table. Size is set with the UCI `Hash` option
(default 64).

**No repetition or fifty-move detection in search yet**, so no score
depends on the path to a position, and a TT score can be reused wherever
the position recurs. When repetition detection arrives, that stops being
true: the same position can be a draw on one path and not another. Then
this needs revisiting.

## Quiescence search: no TT inside it, and SEE as its own step

Decided before writing the code (Weeks 7-8, step 2).

**What it searches.** At depth 0 the search no longer returns the static
eval. It keeps searching captures, and queen promotions: a pawn about to
promote at the horizon is the same kind of blind spot as a hanging
piece. Other moves are left out.
- **Stand pat:** the side to move may take the static eval instead of
  capturing. If that already reaches beta, the node returns at once.
  Stand pat is what bounds the search: each capture has to *beat*
  standing still.
- **In check,** standing pat isn't an option (the eval of a position where
  you're in check means nothing), so every legal move is searched. That's
  also what lets quiescence see a mate at the horizon.
- **Ply cap:** mutual checks can in principle keep this going, so the
  node returns the static eval at the ply cap (128).
- **Ordering:** captures are ordered by MVV-LVA, as in the main search.

**The TT is not used in quiescence at all: no probe, no store.** The bug
class to avoid is a quiescence score stored at "depth 0" and later reused
as if it were a real search result. The main search's rule is "usable if
stored depth >= remaining depth". So a depth-0 entry could be read by a
depth-0 probe, or by nothing, depending on details that are easy to get
wrong: the depth type, or an off-by-one in what "depth 0" means once
quiescence has its own depth convention. Some engines store quiescence
results with an explicit marker. Here, not storing them at all makes the
bug impossible by construction: every entry in the table has depth >= 1
and came from the main search.

The cost is re-searching capture sequences quiescence has already
resolved. Quiescence nodes are cheap and mostly short, so that cost is
smaller than the risk. Storing them with a marker can be its own later
experiment.

The main search's own entries are consistent with this. A depth-d entry
now means "d plies, then quiescence", and every search in the engine
(and every search in a given test) uses the same rule, so an entry
always means the same thing to whoever reads it. The exact-match argument
in the TT entry still holds, since quiescence nodes never probe.

**SEE is its own step, with its own SPRT.** SEE (static exchange
evaluation) lets quiescence skip captures that lose material. The review
suggested building it into quiescence from the start, because without
it the capture search can blow up in tactical positions. It stays
separate here so each gets its own measured Elo, as every feature so far
has. The blow-up concern gets measured instead of assumed: quiescence node
counts on bench and on tactical positions. If they explode, SEE moves
forward.

**Correctness check (revised once implemented):** the plan was a
full-width reference quiescence for `negamaxReference`'s leaves, matched
exactly as before. Full width turned out to be exponential on crowded
positions: most bench positions don't finish even at depth 0. So it
became a chain of two links:
1. The engine against a *textbook* reference quiescence: fail-hard
   alpha-beta with its own capture ordering, written separately. It's
   exact with a full window and cheap enough for every bench position.
2. The textbook reference, and the engine itself, against the full-width
   definition, wherever that finishes. That's always on 8 small positions
   built to exercise every rule, and on whichever bench positions finish.

The gap that's left, and it's logged: on sharp, crowded positions,
link 2 only holds by inference. The old no-quiescence comparison stays
too, through a switch that turns quiescence off.

## SEE: what it prunes, and why pruned quiescence can't match the unpruned oracle

Decided before writing the code (Weeks 7-8, step 3).

**SEE (static exchange evaluation)** predicts the material result of a
capture by playing out only the exchange on the target square, each
side recapturing with its least valuable attacker, either side free to
stop when continuing would lose more. It's the standard swap-list
algorithm:
- **X-rays:** as each attacker leaves the square, sliders lined up behind
  it join in. Attackers are recomputed through the magic lookups with
  that attacker removed from the occupancy.
- **The king** may recapture only if the other side has nothing left
  attacking the square.
- **Pins** are ignored: SEE uses pseudo-legal attacks, as is usual,
  since checking legality for every hypothetical recapture would cost
  more than SEE saves. A pinned defender therefore counts as a defender.
- **Promotions during the exchange** aren't modeled.

**The pruning rule:** in quiescence, when not in check, a capture whose
SEE is negative (it loses material on that square) is skipped. Equal
trades (SEE 0) are still searched, and so are promotions (they aren't
pruned at all). The main search is unchanged: SEE doesn't prune or
reorder there in this step.

**Pruned quiescence is not expected to return the same value as
unpruned quiescence.** The review suggested holding SEE-pruned
quiescence to the existing oracle's exact score, on the grounds that
excluding a losing capture shouldn't change the evaluation. In general it
does. SEE only sees one square, and a capture that loses on its square
can still be the best move in the capture tree:
- it gives check, and the in-check search finds a mate behind it;
- it removes an overloaded defender, and the recapture leaves another
  piece hanging, which the next capture takes.

Pruning trades that accuracy for speed. That's the bet SEE makes, and
the SPRT decides whether it pays. An exact-match test against the
*unpruned* oracle would fail on correct code. Loosening it until it
passes would test nothing.

**So the check splits into three parts:**
1. **SEE itself** against an exact one-square reference: a brute-force
   minimax over *legal* captures on the target square only, by
   make/unmake, where either side may stop. Where they differ, every
   difference has to come from one of SEE's documented simplifications
   (pins, promotions inside the exchange). Each difference is printed
   and classified, not waved through.
2. **Pruned quiescence** against the same textbook reference
   quiescence, given the same pruning rule. This is the existing oracle
   with a switch, not a new one. It checks that the engine implements
   "skip negative-SEE captures" correctly, exactly as before. Bug
   injection goes here too: planting a wrong threshold, or pruning while
   in check, must fail.
3. **What pruning changes,** measured and not asserted: how often the
   pruned and unpruned quiescence values differ, on bench and on the 46
   sharp real-game positions. That's the price of the speed, and it goes
   into the log.

**What's expected:** mostly a node-count story. The cost should fall
most on the sharp positions that quiescence made expensive (up to 14x on
bench), so those get measured on their own, not just in the bench
average. The Elo effect could go either way: fewer nodes buy depth, and
the occasional pruned sacrifice costs accuracy. A large Elo jump gets
the harness checked before it's believed.

## Move ordering also decides which move is played

In theory, move ordering only affects speed: alpha-beta returns the same
score whatever order moves are searched in. In practice it also decides
*which move is played* when several moves tie for the best score, because
the search keeps the first one it finds. With a material-only eval, ties
are the norm: most quiet moves score exactly the same.

So until the eval can tell quiet moves apart, any change to how quiet
moves are ordered is also a change to how the engine plays, and has to be
judged by games (SPRT, plus `tools/pgn_stats.py` for what changed), not by
node counts. Generation order, pawn moves first, happens to be a decent
tie-break for a material-only engine: pushing pawns is its main way to
make progress. The history heuristic lost 21 Elo largely by replacing it
(see docs/LOG.md, Weeks 5-6 step 4). A positional evaluation should make
this much less of an issue, since it breaks most of these ties on merit.

**Resolved in Weeks 9-10:** with PeSTO's tapered tables, the same history
code changes the played move in 5 of 400 real-game positions instead of
87 (history table carried between positions in both cases), and it went
from −21 Elo to about +8 (kept). Quiet-move ordering is mostly a speed
question again.

## Choosing SPRT bounds: "clearly better" vs. "not harmful"

An SPRT answers a yes/no question, and the bounds pick which question.
They are two different tests, not a looser and a stricter version of one.

- **`[0, 5]`, "is this clearly better?"** Use it for a change that exists
  to gain strength: a new heuristic, an eval term. Accepting means there's
  good evidence it gains Elo; rejecting means there's good evidence it
  doesn't.
- **`[-3, 1]`, "is this at least not harmful?"** Use it for a change kept
  for some other reason: a refactor, a speedup that shouldn't change
  play, or groundwork a later feature needs. Accepting means it doesn't
  lose more than a few Elo, which is all that was ever being claimed.

Picking the wrong one wastes hours. A change whose real effect is under
~5 Elo, tested at `[0, 5]`, will usually run to the game cap without a
verdict. That isn't evidence either way; it's the test saying the effect
is smaller than it can resolve. Running more games with the same bounds
doesn't fix that. Asking the right question from the start does.

An inconclusive result only means "keep it" when it leans positive, or
at least not negative. If it trends toward a loss (negative Elo, LLR
heading for the lower bound), drop the change, whether or not the result
is significant. `docs/LOG.md`'s Weeks 5-6 step 1 is the worked example:
PV-line ordering, tested at `[0, 5]` when `[-3, 1]` was the question it
could actually answer.

## `negamaxReference` stays; `alphaBeta` is what actually plays

Week 3 didn't turn negamax *into* alpha-beta by adding pruning to the same
function -- it added a second function, `alphaBetaRec`, next to the
untouched `negamaxReferenceRec`. `think()` (and `bench`) now call the
alpha-beta path; the reference path only gets called from
`search_differential_test.cpp`. Same reasoning as keeping
`BitBoard::generateLegalMovesReference()` around after the pin/check-mask
rewrite (see that entry): alpha-beta's whole justification is "same answer,
less work," and the only way to actually check that claim is to have the
"more work, obviously correct" version still available to check it
against -- not trust that a diff of the pruning logic alone proves it.

The differential test compares *score and best move*, not node counts,
at every depth 1-4 across all 50 bench positions -- alpha-beta must return
identically, since pruning is only supposed to change how much of the
tree gets visited, never the value returned. It also logs the node ratio
(reference nodes / alpha-beta nodes) per depth, which should *grow* with
depth (deeper search means more of the tree becomes provably irrelevant
once a good-enough move is found elsewhere) -- a flat ratio across depths
would mean the cutoffs aren't actually cutting, i.e. a bug, even if the
scores still happened to match by coincidence at shallow depth.

Root move ordering (try the previous iteration's best move first, during
`think()`'s iterative deepening) only ever applies at ply 0 --
`alphaBetaRec`'s recursive calls always pass `nullptr` for the ordering
hint. This is what keeps alpha-beta's root-level tie-breaking identical to
the reference's (both take the first move to *strictly* improve on the
best-so-far, in the same iteration order, when no ordering hint is
active) for the differential test, where there's no "previous iteration"
to seed ordering from in the first place.

## Bench's position set is generated once, then frozen

`bench_positions.h`'s 50 FENs come from `tools/bench_position_finder.cpp`
(committed, run once, output pasted in -- same pattern as
`magic_numbers.h`'s magic numbers), not computed fresh each time `bench`
runs. The positions themselves are a mix: the 6 standard CPW perft
positions (already known-good, decent tactical variety) plus 44 snapshots
taken every few plies through one deterministic self-play game (fixed RNG
seed picking among legal moves), which is a cheap way to get real
opening/middlegame/endgame diversity that's *guaranteed valid* -- every
position was actually reached by the engine's own verified move
generator, not hand-typed and possibly wrong.

Freezing the set matters for the same reason `magic_numbers.h` is frozen:
`bench`'s whole point is comparing search speed release to release. If the
position set could silently change (e.g. regenerated fresh each run, or
drifting if movegen logic changes what "legal self-play" produces), a
faster or slower `bench` number wouldn't tell you whether the *search* got
faster -- it might just be measuring a different, easier or harder, set of
positions. `bench_position_finder.cpp` stays in the repo so the set *can*
be deliberately regenerated later, but that's an explicit choice, not an
accident of when someone happened to run `bench`.

## Search runs on a copy of the board, not a shared one

`Search::think(BitBoard board, ...)` takes the board *by value*. The UCI
loop's `g_board` and the search thread's copy are then two entirely
separate objects, so there's no shared mutable state between the thread
handling new stdin commands and the thread walking the search tree --
no mutex, no synchronization needed for board access at all. The only
thing they share is the `std::atomic<bool>& stop` flag, which is what
"stop" actually needs to be instant: the UCI thread never blocks on
anything except (briefly) `thread::join()` after flipping that flag.

## The horizon effect (still present after alpha-beta)

Weeks 1-2 built plain negamax with no move ordering and no quiescence
search; Week 3 added alpha-beta pruning (see the `negamaxReference`/
`alphaBeta` entry below), which changes *how much of the tree* gets
visited, not *how deep* the search actually looks or what it does at the
leaves. So this is still true after Week 3: from a position where a pawn
is attacked, both "defend it" and "ignore it" can score identically if the
search isn't deep enough to see the capture *and* the recapture -- seeing
that a defended pawn stays defended costs one more ply than seeing that an
undefended one falls. `docs/LOG.md`'s Phase 2 Weeks 1-2 entry has a
concrete example; quiescence search (extending the search at capture-heavy
nodes until things go quiet) is the standard fix, and comes in a later
phase. (It came in Weeks 7-8; see the quiescence entry above.)

## `generateLegalMovesReference()` stays, even though nothing calls it in play

`BitBoard` has two legal-move generators: `generateLegalMoves()` (the fast
pin/check-mask one, Week 8) and `generateLegalMovesReference()` (the
make/unmake one it replaced). The second isn't dead code waiting to be
deleted -- `bitboard_differential_test.cpp` diffs the two against each
other, move-for-move, at every node to depth 4, which is the only test in
the suite that can't be fooled by two bugs cancelling out in perft's
aggregate node counts. Losing the reference implementation would mean
losing the one test that checks the fast generator's *actual output*
rather than a count derived from it.

## Pin and check masks: legal moves without make/unmake

The old (Week 0-7) `generateLegalMoves()`, on both boards, generated
pseudo-legal moves and filtered them by actually making each one, checking
whether the side that moved is in check, then unmaking. Correct, but
expensive per candidate: a full board mutation and a full attacked-square
recomputation, for every pseudo-legal move, even though most moves in most
positions are legal and didn't need checking that hard. `BitBoard`'s
version (Week 8) instead computes, once per position, which squares
*any* move needs to avoid or must land on, then checks each pseudo-legal
move against those bitmasks -- no mutation, no `unmakeMove`, no recomputing
attacks per candidate.

Two pieces of information make this possible:

**Checkers and `checkMask`.** `checkers` is every enemy piece currently
attacking the king (computed the same way `isSquareAttacked` would, just
keeping the attackers' bitboard instead of a bool). If there's exactly
one, any move *other than a king move* is legal only if it captures that
checker or (for a sliding checker) interposes between it and the king --
that's `checkMask`. If there are two or more, no non-king move can address
both at once, so `checkMask` is 0 and every non-king pseudo-legal move is
simply skipped. The king itself is never restricted by `checkMask` -- it's
checked separately, and can always try to step out of check regardless of
how many checkers there are.

**Pinned pieces and `pinRay`.** A piece is pinned if it's the *nearest*
piece between the king and an enemy slider along one of the 8 directions,
and removing it would expose the king to that slider. Finding this without
looking at every enemy piece individually: take the king's rook-style (or
bishop-style) attack ray against the real board (`rayFromKingFull` --
it stops at the first piece in each direction, friend or foe); AND that
with the side's own pieces to get "the nearest own piece in each
direction, if any." For each such candidate, recompute the king's ray with
*only that one piece* removed from occupancy (`occWithoutC`); if the newly
reachable squares include an enemy rook/queen (or bishop/queen), the
candidate is pinned, and its legal destinations are exactly the ray
between the king and that pinner (plus capturing the pinner itself) --
found the same way `checkMask`'s "squares between king and slider checker"
is: the intersection of the ray from the king and the ray from the pinner
share only the one line connecting them, so their `&` is precisely that
line, no matter which of the 8 directions it happens to be.

A move is legal, in this scheme, if: it's a king move to a square that
isn't attacked (computed with the king itself removed from occupancy, so a
slider's ray can't be blocked by the square the king is *leaving* -- the
classic "king can't retreat straight back along a check ray" bug); or it's
a non-king move whose destination is in `checkMask` (trivially true when
not in check) and, if the moving piece is pinned, also in `pinRay`.

**En passant is still a special case.** The "two pawns vanish from the
same rank simultaneously" bug (see `EnPassantCannotExposeKingOnRank` in
both `special_rules_test.cpp` and `bitboard_special_rules_test.cpp`) isn't
caught by the per-piece pin check above -- neither pawn is individually
pinned before the move, since each still blocks the rank on its own. En
passant moves get one extra check: simulate the capture on a scratch
occupancy bitboard (both pawns removed, moving pawn added at its
destination) and test whether the king is now attacked by a rook/queen or
bishop/queen via that hypothetical occupancy. Still O(1) -- two magic
lookups -- just not foldable into the general pin/check bitmasks the way
every other move is.

`Board` (the mailbox array) keeps its original make/unmake-based legality
-- it's the reference implementation precisely because it's simple enough
to trust by inspection, and per-node cost was never its problem to solve.
The speed comparison this unlocks is in `docs/LOG.md`'s Week 8 entry.

## Why magic bitboards work

The problem: a rook's attacks depend on which of the (up to 14) squares on
its rank/file are occupied -- 2^14 possible occupancy patterns to worry
about, in principle. Looking up "attacks for this exact occupancy" in a
table naively would need a table indexed by the whole 64-bit occupied
board, which is far too large. Two observations shrink that to something
a table can actually hold:

1. **Only squares between the rook and the edge matter.** A piece sitting
   past where the rook's ray would already have stopped changes nothing.
   That shrinks "which squares matter" from up to 64 bits down to at most
   12 (rook) or 9 (bishop) relevant squares per origin square -- the
   `mask` in `sliding_attacks.h`. 12 bits is 4096 possible patterns, small
   enough to hold a table for.
2. **Different occupancy patterns often produce the *same* attack set.**
   If the nearest blocker in each direction is unchanged, the attack set
   is unchanged, no matter what else on the board moved. So the table
   doesn't need one entry per occupancy pattern -- it needs one entry per
   *distinct attack set*, which is fewer.

A magic number is a multiplier chosen so that `(relevant_occupancy *
magic) >> shift` sends every occupancy pattern that shares an attack set
to the same table slot, and different attack sets to different slots.
Multiplying by a 64-bit constant scrambles the mask's bits across the
whole 64-bit product; keeping only the top `bits = popcount(mask)` bits of
that product (the `>> shift`) is what turns "some subset of up to 12
scattered bits" into "a dense index from 0 to 2^bits - 1" that can index
straight into an array. There's no closed-form way to pick a magic that
does this correctly for a given mask, so `tools/magic_finder.cpp` finds
one by trying random sparse 64-bit numbers and checking, for every subset
of the mask, that its index never collides with a different attack set
(same attack set landing on the same index -- a "benign collision" -- is
fine and expected, since that's the whole compression). Once one is found
for a square, it works for every occupancy of that square forever -- the
table only has to be built once, at startup (`magic.cpp`), not per move.

The result: `Magic::rookAttacks(s, occupied)` is `((occupied & mask) *
magic) >> shift` followed by one array read -- O(1), replacing the O(square
count along the ray) walk `BitBoard::genSlidingMoves` used before. See
docs/LOG.md's Week 7 entry for what that's worth in practice.

## Mailbox board before bitboards

Started with a flat 64-entry array indexed by square instead of bitboards.
It's slower but every operation — "what's on e4", "print the board" — is a
direct array read, so a movegen bug is easy to see by eye. Bitboards come
once perft is proven correct on the simple version, so any new bug after
that point is localized to the bitboard/magic-number code, not tangled up
with a still-unproven move generator.

## Perft correctness is GoogleTest; perft_test.exe is a benchmark tool

Two different jobs used to live in one binary: `perft_test.exe` both
asserted the node counts were right (pass/fail, wired into ctest as
`perft_quick`/`perft_full`) and printed nps per depth for tracking speed.
They're now split. `PerftFast`/`PerftSlow` (`engine/tests/perft_gtest.cpp`,
`perft_slow_gtest.cpp`) are real GoogleTest cases, one per position/depth
pair, sharing their data (`perft_cases.h`) with nothing but the two source
files. `perft_test.exe` keeps existing exactly as before -- same output,
same `--full` flag -- but is no longer registered with ctest anywhere; it's
a benchmark/bisection tool now, not a test.

The reason isn't test framework purity, it's failure legibility: the old
harness's pass/fail was one ctest entry ("perft_quick failed"), and finding
out *which* of 6 positions at *which* depth broke meant reading its stdout.
`PerftFast`/`PerftSlow` make that the test's name --
`StandardPositions/PerftSlow.MatchesKnownNodeCount/Kiwipete_Depth5` failing
says everything perft_test.exe's old output required a human to go find.

`PerftSlow` is a separate *binary* from `PerftFast`, not just a separate
`TEST` suite in the same one, because CTest labels apply per test binary
via `gtest_discover_tests(... PROPERTIES LABELS slow ...)` -- there's no
per-`TEST_P`-instance label within one discovered binary, so the fast/slow
split needed a binary boundary to hang the label on.

## Bitboards (Week 6), then magic bitboards for sliders (Week 7)

`BitBoard` replaces the mailbox's 64-entry array with 12 `uint64_t`s (one
per piece/color, indexed by the `Piece` enum below) plus occupancy boards.
Knights and kings use precomputed per-square attack bitboards (same idea
as the mailbox's attack tables, just a `uint64_t` instead of a
`vector<Square>`), and pawns move in bulk via shifts (`<<8` for a push,
`<<7`/`<<9` for diagonal captures, masked against `FILE_A`/`FILE_H` to
stop wraparound at the board edge).

Sliding pieces (bishop/rook/queen) originally walked rays one square at a
time, same algorithm as the mailbox version, just testing bits in the
occupancy board instead of array entries -- deliberately not magic
bitboards yet, since the original plan deferred those to "once the simple
version works." A week later, it did, so `Magic::rookAttacks`/
`bishopAttacks` (see "Why magic bitboards work," above) replaced the ray
walk in `genSlidingMoves` and in `isSquareAttacked`'s sliding checks.
Comparing all three -- mailbox, bitboard-without-magic, bitboard-with-magic
-- is exactly why the ray-walk version stayed in the git history rather
than getting edited in place: docs/LOG.md's Week 6 and Week 7 entries
each needed a real "before" to measure against.

## Array and bitboard versions run side by side, verified against each other

`Board` (mailbox) and `BitBoard` aren't a replace-and-delete rewrite --
both exist, both pass the exact same perft suites
(`PerftFast`/`PerftSlow` vs `BitBoardPerftFast`/`BitBoardPerftSlow`,
sharing their expected-count data in `perft_cases.h`) checked against the
same known-correct numbers, not just against each other. If `BitBoard` had
a bug that happened to match a bug in `Board`, cross-checking them against
each other wouldn't catch it; checking both against the CPW reference
values would.

`perft.h`'s `perft()`/`perftDivide()` are templates on the board type for
exactly this reason: `perft_test.exe` runs the identical counting/timing
code against both, so the nps comparison in `docs/LOG.md` isn't measuring
two different benchmark harnesses that might weight things differently --
it's the same loop, same clock calls, different `BoardT`.

## `char squares_[64]` and `Square = int`, not enums

The roadmap's plan called for `enum Piece board[64]`, `enum Color`, and an
`enum Square`. What's here instead is `char squares_[64]` holding FEN piece
letters directly (`'P'`/`'p'`, `'.'` for empty) and `using Square = int`.

This maps straight onto FEN — `setFromFEN`/`toFEN` don't need a
letter-to-enum translation table in either direction — and it's already
verified correct by perft to depth 6. `Color` is a real enum today because
nothing needed it not to be; `Piece`/`Square` stayed loose because nothing
has needed them typed yet.

That changed at bitboards: `BitBoard::pieces_` is indexed as
`pieces_[piece]` (12 of them, one per piece/color combination), so `Piece`
is now a real enum (`types.h`) built as `Color * 6 + PieceType`. `Square`
stayed `int` even there — it only earns its own enum once square/int
mix-ups are worth the compiler catching, which still isn't the case.

## `Move` packed into 16 bits

A move is 6 bits from-square + 6 bits to-square + 4 bits flag (the 14 flag
values -- quiet, double push, 2 castle sides, capture, en passant, 4
promotion types, 4 promotion-captures -- fit exactly in 4 bits), stored as a
single `uint16_t` behind accessor methods (`from()`, `to()`, `flag()`)
instead of a plain `{Square, Square, MoveFlag}` struct. A `static_assert`
pins `sizeof(Move) == 2`.

This isn't about the arithmetic being faster -- computing three field
accesses from one packed integer costs a few shifts and masks, more work
per access than reading three struct members directly. It's about volume:
move generation produces these by the millions once search exists, and a
transposition table holds roughly one per node explored, so the table's
size is bounded by how many `Move`s fit in cache/memory. 2 bytes instead of
the ~12 a `{int, int, MoveFlag}` struct costs (with padding) is a 6x
difference in how many moves fit in a cache line -- more relevant to
overall speed than the extra shift-and-mask per access ever is.

Adopted now, ahead of when it actually pays for itself (there's no search or
TT yet), because retrofitting the packed representation later would mean
touching every call site that builds or reads a `Move` a second time.
Doing it once, while movegen is still small and perft-verifiable after each
change, was cheaper than doing it twice.

## Knight/king attack tables, precomputed once

`genKnightMoves`, `genKingMoves`, and `isSquareAttacked`'s knight/king
checks used to each loop over their own copy of the same 8 offset pairs and
bounds-check them per call. They now share one `std::array<std::vector
<Square>, 64>` per piece type, built once via a function-local `static`
(lazy-initialized on first use) and indexed directly by origin square.
Same information, computed once instead of ~8 times per call site per node
-- and it collapsed three copies of the offset table down to one. Measured
effect: the full perft suite (`--full`) dropped from ~130s to ~52s after
this and the `Move` packing landed together, on the same machine.

This is the mailbox-board analogue of what bitboards give sliding pieces
for free later (a lookup instead of a walk); knights and kings don't slide,
so a plain table already gets the benefit without needing magic bitboards.

## Legality via make/unmake, not board copies

`generateLegalMoves()` checks legality by making each pseudo-legal move on
the *real* board, checking whether the side that just moved is in check,
then unmaking — rather than copying the board and testing the copy. Copying
(including move history, for undo) is a needless allocation on every single
node of the search tree; make/unmake is O(1) extra state (one `UndoInfo`)
and the undo stack already needs to exist for the search itself.

## Zobrist hashing is incremental from the start

`Board::makeMove` XORs the specific keys that changed (moved piece, captured
piece, castling right lost, en-passant file) rather than recomputing the
hash from the whole board every move. Recomputing is `O(64)` per move and
this hash gets touched on every node of every future search; incremental is
`O(1)`. Correctness of the incremental version is checked by
`perftVerifyZobrist()`, which compares it against the O(64) recompute at
every perft node — the two versions coexist for exactly this reason.

## Sanitizers default off on MinGW

`ENABLE_SANITIZERS` defaults to `OFF` when the compiler is MinGW and `ON`
otherwise. The UCRT64 GCC used for local Windows builds doesn't ship
`libasan`/`libubsan`, so `-fsanitize=address,undefined` fails at *link* time,
not compile time — a confusing failure mode if it were left on by default.
CI runs on `ubuntu-latest`, where the libraries exist, so the sanitizer path
still gets exercised on every push; it's just not the default locally.

## CI runs on Ubuntu, not Windows

The engine is portable C++20 with no Windows-specific code, and Ubuntu's
toolchain has full sanitizer support and no path-related toolchain quirks
(see `docs/LOG.md`'s `default-manifest.o` entry) to work around in a CI
image. Windows-specific packaging (e.g. the WebAssembly/web build in later
phases) can get its own job when that phase starts.

# Phase 3: Ply in the browser

## The engine in WebAssembly, in a Web Worker (Weeks 1-2)

Phase 3 makes Ply an installable web app (PWA) that runs entirely on the
phone: the engine is compiled to WebAssembly with Emscripten and runs in a
Web Worker, so the page never blocks and nothing needs a server after
install.

**Same engine, a second front end, no fork.** `UCI::loop()` becomes
`getline` around `bool UCI::handle(const std::string &line)`; the native
binary keeps reading stdin, and the WASM build's `ply_command(const char*)`
(in `wasm_main.cpp`) calls the same `handle()`. Output needs no change:
Emscripten hands each `std::cout` line to `Module.print`, which the worker
posts to the page. Commands that arrive before the module has loaded are
queued in the worker and fed in order.

**Threads: pthreads, kept.** `go` still starts the search on a
`std::thread` and `stop` still sets the atomic flag, so `stop` and
infinite analysis behave exactly as native. The cost: Emscripten's
pthreads need `SharedArrayBuffer`, which browsers give only to
cross-origin-isolated pages (`Cross-Origin-Opener-Policy: same-origin`,
`Cross-Origin-Embedder-Policy: require-corp`). The dev server, Vercel and
the service worker (Weeks 12-13) all have to send those headers. One known
risk, tested first: output from the search thread is proxied to the
worker's main thread, which blocks in `stop` while joining the search. If
that deadlocks, work stops for a decision (the fallback, a single-threaded
build, is not taken without the user's OK).

**Memory: fixed, no growth.** Emscripten warns that `ALLOW_MEMORY_GROWTH`
with pthreads slows every memory access, so the heap is a fixed
`INITIAL_MEMORY` of 128 MiB: the 64 MiB bench table plus the 32 MiB game
table at once (96 MiB) plus 32 MiB for everything else (search vectors,
thread stacks, the runtime). A table can never outgrow it because the
WASM build caps the Hash option at 32.

**Hash: 64 native, 32 in WASM, 64 in bench everywhere.** The default
comes from a compile define, `PLY_DEFAULT_HASH_MB`, so the phone never
allocates 64 MiB just to start. `bench` uses its own table, now fixed at
64 MiB instead of the UCI default, so its node count doesn't depend on the
build. The table index is `key & mask` on a `uint64_t` and `TTEntry` is
asserted to be 16 bytes, so wasm32's 32-bit `size_t` doesn't change which
slot a position uses.

**Bench must match.** The WASM `bench` must search exactly the native
node count (289,924 at depth 5). The same code on the same positions
can't legitimately differ; a different count is a bug.

**Predictions** (before the first WASM build): node count identical;
speed 0.55-0.8x native on this laptop (native 1.76M nps, so about
1.0-1.4M), since wasm has native 64-bit integers and popcount/ctz but no
`-march=native` (BMI2, etc.) and pays bounds checks; a mid-range Android
phone 3-5x slower than that.

**Builds.** Emscripten is pinned at **7.0.3** (emsdk
`releases-2762556ab2453559dda8ae47fd0649e65afcf424`, bundled Node
24.19.0); `tools/wasm/build.sh` refuses any other `emcc`. **WASM builds
run only on CI** (`.github/workflows/wasm.yml`, emsdk tag 7.0.3): it
builds `ply_wasm`, takes the native bench on the same runner, fails
unless the WASM bench equals it, runs the WASM unit tests, the protocol
and memory-stress checks and the `ply-engine.ts` tests, and uploads
`ply.js` / `ply.wasm` as the `ply-wasm` artifact. (Weeks 1-2 used a local
WSL Ubuntu 24.04.5 build first; CI's output was byte-identical, and WSL
was removed on 2026-12-06.) The build outputs are git-ignored; for local
testing, download the artifact into `web/engine/`.

**Memory, after the first phone run.** Two rules keep the fixed heap from
fragmenting (LOG.md, 2026-12-06). Bench's 64 MiB table is a
function-level `static`: it is allocated the first time bench runs (never,
in the app) and then kept. The game table is allocated once at its WASM
maximum, 32 MiB, and `resize` reuses that storage. Nothing large is freed
and allocated again.

## The board and the play page (Weeks 3-5)

The goal is a full game against Ply in the browser, on a desktop and on
the phone, with the engine running on the device. Next.js 16 (App Router,
TypeScript strict, React 19, versions pinned exactly) in `web/`, styled
with CSS Modules.

**One place for the rules: the engine.** The app doesn't implement chess.
A non-UCI command, `legalmoves`, answers for the engine's current
position (whatever the last `position` set) in one line:

    legalmoves status <s> check <yes|no> fen <6-field FEN> moves <uci> <uci> ...

- `<s>` is one of `ongoing`, `checkmate`, `stalemate`, `repetition`,
  `fifty` or `insufficient`.
- `moves` is empty when the game is over.
- A position with no legal moves is mate or stalemate, whatever else is
  true: mate on the 100th half-move still wins. Otherwise insufficient
  material, then threefold repetition, then the 50-move rule (halfmove
  clock ≥ 100).
- **Insufficient material** is the engine's existing definition: K v K,
  K+minor v K, and K+B v K+B on same-coloured squares. Positions with
  three or more bishops all on one colour also can't be mated, but the
  engine says "not insufficient" there, and the game goes on to the
  50-move rule. That is rare enough to leave.
- **Threefold** counts earlier occurrences of the position (same Zobrist
  hash, same side to move) since the last irreversible move, through a
  new `BitBoard::repetitionCount()`. The search keeps using its own
  twofold `isRepetition()`, so search and bench don't change.

The app sends `position ...` and then `legalmoves` after every move, its
own and Ply's. It renders the board from the returned FEN. It allows only
the listed moves: from-square to to-square, with the promotion picker when
the listed moves have a promotion suffix. Game end comes from `status`.

**`legalmoves` answers mid-search.** The UCI handler runs on the worker's
own thread. In WASM that's the worker's main thread; the search runs on a
pthread and gets a copy of the board when it starts (`std::thread(think,
g_board, ...)`). So `legalmoves` reads a board the search doesn't touch.
This is tested, not assumed: natively with a gtest, and in WASM with a
protocol check that asks during `go infinite` and needs the answer within
a deadline, before the bestmove.

**chess.js only in tests.** chess.js (BSD-2-Clause) is a devDependency
used to cross-check `legalmoves` against the WASM engine. The check covers
the bench positions plus a few thousand positions from seeded random
games, and compares the moves, check, status and FEN. chess.js writes an
en-passant square only when a capture is possible, so that field is
normalised before comparing. The production build is checked to contain
no chess.js.

**Engine files are served, not bundled.** `ply-worker.js`, `ply.js` and
`ply.wasm` live in `web/public/engine/` and load as
`new Worker("/engine/ply-worker.js", { type: "module" })`. Bundling
Emscripten's pthread output (it loads itself again for each thread) is
fragile. `ply-engine.ts` moves to `web/lib/`. The WASM files stay
git-ignored. `npm run engine:fetch` downloads the latest `ply-wasm` CI
artifact with `gh`, since there is no local Emscripten any more.

**Static export, with COOP/COEP.** The production build is a static
export (`output: "export"`): no server code, which fits offline play, the
PWA and Vercel. A static export can't send headers. So `next dev` gets
COOP/COEP from `headers()` in `next.config.ts` (the export is switched on
only for `next build`), and Vercel gets them from `vercel.json` in Weeks
12-13. Day 1 checks `crossOriginIsolated` in the dev server; if it isn't
true, work stops and I report.

**Pieces: placeholders for now.** Letters in circles until the user picks
a permissively licensed set (CC0, MIT or CC-BY, each licence verified at
its source). The set is credited in the app and in the README.

**The board component** (`web/components/Board.tsx`) knows nothing about
the engine. It takes the FEN, the legal moves, the last move, the check
flag, the orientation and an `interactive` flag, and it reports a move
(`onMove(uci)`).
- Tap a piece, then tap a target, for the phone; drag with pointer
  events, for touch and mouse.
- Dots on the legal targets, and highlights for the last move and for
  the king in check.
- A promotion picker, board flip, and file and rank coordinates.
- Keyboard play: the arrow keys move a focus square, and Enter or Space
  picks up and drops. Each square has an `aria-label`, and moves are
  announced in a live region.
- Animation is off under `prefers-reduced-motion`.
- The board is a square sized to the narrower side of the viewport.

**Game state** (`web/lib/game.ts`): a reducer over the moves played (UCI
strings) and the engine's last `legalmoves` answer. It has no rules of
its own. It builds the `position startpos moves ...` line, applies a
move only if it is in the last answer, and keeps the status for the
game-over banner.

**Play page.**
- New game: choose a side and a time per move. The default is 1 s,
  given the phone's ~12x speed gap.
- Ply replies with `go movetime N`.
- At most one search at a time: Undo, New game and Resign stop the
  running search first, and ignore its bestmove.
- The board isn't interactive while Ply thinks.
- Resign is a UI status; the engine has no part in it.

**Tests** (Vitest + Testing Library on jsdom):
- the reducer;
- the board: tap-to-move, drag, an illegal move ignored, the promotion
  picker, flip, keyboard;
- the play loop with a fake engine;
- the `legalmoves` parser;
- the chess.js cross-check against the WASM engine (required on CI).

Native gtests cover `legalmoves` (each status, mid-search). Playwright
stays in Weeks 10-11.

**CI.** The WASM job already builds the engine into the place the app
loads it from (`web/public/engine/`). It goes on to the web checks:
`npm ci`, `tsc`, ESLint, Vitest, then `next build` and the check that
the build contains no chess.js.

**Predictions:**
- **First-load JavaScript** under 150 KB gzipped, not counting
  `ply.wasm` (0.22 MB).
- **`legalmoves` answers** in under 5 ms on the laptop and under 30 ms on
  the phone, during a search too: move generation for one position is
  microseconds, so the time is message passing.
- **Dragging** stays at 60 fps on the Galaxy A05s.
- **The board** is interactive within 1 s of a warm load on the phone.
- **The cross-check** finds 0 differences (outside the documented
  insufficient-material case). Any other difference is a bug, in the
  engine or in the test.
- **Bench:** unchanged at 289,924. `legalmoves` and `repetitionCount()`
  aren't on the search path.

## Thinking panel, SAN, strength, clock, and the Ply design (Weeks 6-7)

The look follows the user's design canvas, "Ply · Chess App Design"
(a claude.ai design artifact): its colours, type, pieces and Play-screen
layout. This step builds the parts the plan covers: the Play screen, the
thinking panel, the eval bar, the depth graph, strength, the clock and
About. Home, Analysis, Saved games and Settings come in later weeks.
- **Colours:** a dark green-grey theme (background #0D1110, surfaces
  #151B19 and #1C2421, text #E9EEEA, accent #8BD3AE) and the canvas's
  light theme, following the system setting.
- **Type:** Inter, and JetBrains Mono for numbers and moves. Both are
  self-hosted by `next/font` at build time, so they work offline.
- **Board:** the "sage" colours (#E6E1CF and #7F9C7C).
- **Pieces: "Ply Flat",** the canvas's own original SVG pieces ("Original,
  made for Ply"), drawn in `PieceView`. This replaces the placeholders,
  and no third-party licence is involved.

**SAN lives in the engine** (the user's decision): a non-UCI command
alongside `legalmoves`.

    san <uci> <uci> ...   ->   san <SAN> <SAN> ...

It converts a move sequence starting from the engine's current position.
Each move is made on a copy of the board, so `g_board` is untouched and
the command answers mid-search like `legalmoves`.
- **Contents of each SAN:** piece letter; disambiguation by file, then
  rank, then both, from the other legal moves of the same piece type to
  the same square; "x" for captures, including en passant; "=Q" for
  promotions; O-O and O-O-O; then "+" or "#" from the position after the
  move.
- **Illegal moves:** an illegal move in the list stops the conversion
  there; the reply has one SAN per legal prefix move.
- **Tests:** gtests for every case, a check that `san` answers during a
  search, and a chess.js SAN cross-check over the same seeded random
  games as `legalmoves`.

**Thinking panel** (the canvas's ThinkingPanel component).
- **Status line:** "Ply is thinking" with animated dots, and the time.
- **Score:** large, from White's point of view (+0.48, -1.20, #3 or
  #-3), with a one-line note ("White is slightly better").
- **Best line:** the PV in SAN, first 8 moves, with move numbers.
- **Stats:** depth, speed (Mn/s) and nodes.
- **Search depth over time:** an SVG polyline of the depth reached at each
  completed iteration against elapsed time, for the current search. No
  chart library: one `<polyline>` and an area `<path>`, recomputed at
  most once per animation frame.
- **Update rate:** `info` lines are collected, and the panel re-renders
  at most once per animation frame and no more than about 10 times a
  second.
- **SAN for the PV:** the PV shows in UCI first and switches to SAN when
  the engine's `san` answer arrives. Answers for an older search are
  dropped (epoch and ply, as before).
- **After Ply moves:** the panel keeps the last search ("Ply's view",
  depth, score, line) until the next one starts.
- **Hide:** a toggle, remembered in `localStorage`.

**Eval bar** (the canvas's EvalBar): from White's point of view. It is
horizontal above the board on a phone and vertical beside it on a
desktop.
- **Fill:** the white share is `1 / (1 + e^(-0.55 x pawns))`, kept
  between 3% and 97%.
- **Mate:** a mate score is capped, not scaled: the bar is full (or
  empty) and the label reads "M".
- **Animation:** changes are animated with a 0.6 s CSS transition
  (cubic-bezier(.2,.8,.2,1)), and the bar "breathes" while Ply thinks.
  Under `prefers-reduced-motion` both are off: the bar jumps to the new
  value.
- **Accessibility:** `role="meter"`, with the score as its value text.

**Strength** (the canvas's levels).
- **Levels:** Easy = `go depth 2`, Medium = `depth 5`, Hard = `depth 9`,
  and Max = no depth cap. Each is combined with a time per move of 0.5,
  1.5 or 5 s (`movetime`); the default is Medium at 1.5 s, as in the
  canvas. The engine honours both limits together: checked, `go depth 3
  movetime 5000` stops at depth 3 and `go depth 30 movetime 300` stops on
  time.
- **No rating claims** beyond the CCRL estimate already logged, and only
  for Max.

**Clock game, built last** (the user's order; stop and report if it
grows past about 2 days).
- **Time controls:** base + increment (3+2, 5+3, 10+5). Both clocks are
  shown in the player bars.
- **Ply's moves:** at Max, `go wtime btime winc binc` (the engine's own
  time management). With a depth cap, `go depth D movetime T`, with T =
  remaining/30 + 3/4 of the increment, at least 100 ms and at most half
  of what is left. (Correction, found while building: the engine ignores
  the clock when `go` has a depth, so "wtime plus a depth cap" would have
  let a capped level think without a time limit.)
- **Flag:** the side whose clock reaches 0 loses. The game state gets a
  "timeout" outcome; it is a UI status, like resignation. Insufficient
  material for the side with time left is not special-cased.
- **Timing:** clocks run on `performance.now()` deltas, not on timer
  ticks.

**About** (the canvas's About screen): engine and app version, the
privacy points, "Source on GitHub" (github.com/AshikaM07/Chess: the
source, releases with the APK, and Issues for bug reports; one public repo
since 2026-12-14), and credits: Ply Flat pieces
(original), and Inter and JetBrains Mono (SIL OFL 1.1). The engine's own
licence is shown as the placeholder the canvas uses ("[LICENCE]") until
the user decides it.

**Predictions:**
- **SAN cross-check:** 0 differences against chess.js on the seeded
  games.
- **`san` speed:** answers in under 5 ms on the phone for an 8-move PV.
- **Panel cost:** Ply's nps with the panel shown is within 5% of hidden.
  The depth graph adds no measurable nps cost: it is drawn from data the
  panel already has, at most once per frame, on the page's thread, not
  the engine's.
- **Update rate:** the panel and graph re-render at most 10 times a
  second during a search, counted in a test with a fake clock.
- **Dragging** stays smooth while Ply thinks: the search is in the
  worker, and the panel's renders are throttled.
- **First-load JS** grows by under 10 KB gzipped, plus the self-hosted
  fonts (about 60-100 KB of woff2, cached after the first load).
- **Bench:** unchanged at 289,924. `san` isn't on the search path.

## Move list, PGN and saved games (Weeks 8-9)

This follows the user's design canvas: MoveList, Analysis (with Import
PGN) and Saved games. The user's decisions: `fromsan` in the engine, a
Lichess CC0 sample in the test corpus, IndexedDB, and navigation by a
header menu on a phone and the canvas's nav rail on a desktop.

**Viewing past positions never touches the engine.**
- **What viewing reads:** the game state already keeps the engine's FEN
  for every position (`fens[ply]`). It now also keeps each position's
  check flag (`checks[ply]`). Viewing move N reads only those: no command
  goes to the engine, so a running search carries on.
- **The board while viewing:** read-only, with a "Back to game" bar. If
  Ply moves meanwhile, its move joins the list but the view stays put.
- **Navigation:** tap or click a move, or use the first / previous / next
  / last buttons ("Move 12 of 24").
- **Keys:** ← → step through moves, and Home / End jump to the start and
  the end. The board uses the arrow keys for its own square focus, so
  these keys step moves only when focus isn't on the board.
- **The list on a phone (changed 2026-12-08, after the user's phone
  check):** the canvas folded older rows away behind "N earlier moves";
  that didn't look tappable and couldn't be scrolled. Now:
  - the compact list (2 rows in Analysis, 3 in Play's Moves tab, 7 on a
    wide screen) holds every move and scrolls, kept on the current move;
  - **All moves** (the user's choice of three layouts) opens the whole
    game in a sheet over the bottom half, the board still in view above.
    A move tapped there shows its position and the sheet stays open; ✕,
    a tap above it, Escape or a swipe down on its handle closes it. In
    both Analysis and Play.
- **Before Play is ready (the user's rule, 2026-12-08): nothing looks
  tappable before it works.** The page's HTML shows before React runs it.
  Until then the tabs and the control bar render disabled, and the board is
  dimmed beside "Loading Ply…". Once React runs, taps on the board while
  the engine is still loading are kept and played when it answers (as
  after each of Ply's moves). `main[data-ready="true"]` marks a Play page
  that React runs and whose engine has answered; tests wait for it rather
  than retrying taps.
- **Every other page too (the user's rule, 2026-12-08):** Home, Analysis
  and Import PGN, Saved, Settings and About render their `<main>` through
  `PageMain`: `data-ready` is `"false"` until React runs the page and what
  it loads first is in, and until then its controls sit in a disabled
  `<fieldset>` (`display: contents`, so the layout is unchanged), dimmed.
  - **Ready means:** Home: the saved game and strength read (so Continue
    and Start game act on them); Saved: the list read; Settings: the
    preferences read; Import PGN: the engine answered and saved games
    listed; Analysis of `#game=<id>`: that game open; About: React runs it.
  - Browser tests open every page with `openPage` (go, then wait for
    `main[data-ready="true"]`); the Android test waits for it too.

**PGN: our own parser and writer** (`web/lib/pgn.ts`, no library).
- **Tokens:**
  - tags `[Name "Value"]`, with `\"` and `\` escapes;
  - move numbers (`12.` and `12...`);
  - SAN moves;
  - results (`1-0`, `0-1`, `1/2-1/2`, `*`).
- **Skipped safely:**
  - `{…}` comments (they can't nest, and a `}` ends them) and `;` to end
    of line;
  - `( … )` variations, nested to any depth;
  - NAGs (`$14`) and suffix marks (`!`, `?`, `!!`, `?!`);
  - `%` escape lines;
  - a byte-order mark and CRLF line endings.
- **Several games in one text:** they are split apart. A `[FEN]` tag (with
  `[SetUp "1"]`) starts a game from that position, for viewing.
- **Moves are checked by the engine, not the app.** A new non-UCI command,
  `fromsan`, converts SAN to UCI starting from the current position:

      fromsan <SAN> <SAN> ...  ->  fromsan <uci> ... [error <n> illegal|ambiguous <SAN>]

  It matches each SAN against the engine's own SAN (from `toSan`) for
  every legal move. Before matching, it removes "+", "#", "!" and "?"
  marks, reads "0-0" and "0-0-0" as O-O and O-O-O, and accepts a
  promotion written without "=" ("e8Q").

  A SAN that matches no legal move is "illegal". An under-specified one
  that matches several (for example "Nd2" when both knights can go there)
  is "ambiguous". One round trip per game: the app sends `position
  startpos` (or `position fen`), then one `fromsan` with all the moves.
- **Errors** carry a line and column, and say what was expected. For
  example: "Line 12, column 7: 'Nf9' isn't a legal move for White at move
  23", "Comment opened at line 4 never closes", "Unexpected ')' at line
  9", "No moves", "Unknown result '2-0'".
- **Writer:**
  - the seven standard tags in order (Event, Site, Date, Round, White,
    Black, Result), plus TimeControl for clock games, Termination and
    PlyCount;
  - SAN movetext with move numbers, wrapped at 80 columns, ending with the
    result.
- **Test corpus** (`web/test/pgn-corpus/`, a few MB at most), with a
  README recording sources, licences and how each sample was chosen:
  - **Lichess:** a seeded random sample from one month of the Lichess open
    database (CC0), made by a script. The full download stays outside the
    repo, in `chess-data`.
  - **Our own games:** a seeded random sample of our fastchess and
    gauntlet PGNs from `chess-data`, with real engine comments such as
    `{+0.35/12 0.21s}`.
  - **Tricky cases:** a hand-written set of edge cases.
  - **Checks:** every game round-trips (parse, write, parse again gives
    the same moves) and agrees move for move with chess.js's PGN loader
    (a devDependency, as before).

**Saved games: IndexedDB** (the user's decision).
- **Why IndexedDB, not localStorage:**
  - IndexedDB writes are asynchronous; a localStorage save rewrites one
    big string synchronously on the main thread.
  - Its quota is far larger than localStorage's ~5 MB.
  - It stores records directly, with an index by date.
- **Wrapper:** my own, about 60 lines over the raw API (`web/lib/store.ts`,
  no library). The app calls `navigator.storage.persist()` once, so the
  browser doesn't evict the games when space runs short. The result is
  logged; it may be refused, and then the app goes on.
- **Saving:** every finished game is saved automatically (the canvas:
  "Every game you finish against Ply is saved here"), including
  resignation and loss on time. Games in progress ("Continue game") come
  with the Home screen, later.
- **A record holds:** id, save time, the PGN, result, how the game ended,
  your side, strength, time control, number of moves and the final FEN.
- **The screen (the canvas's):**
  - a game count and filters (All, Wins, Losses, Draws);
  - cards with a small board of the final position;
  - Open, Export (download a .pgn or copy it) and Delete, with a
    confirmation;
  - "Saved on this device only";
  - the canvas's empty state.
- **Tests:** with `fake-indexeddb` (a devDependency).

**Import PGN and the viewer** (the canvas's Analysis screen).
- **Input:** paste a PGN, or upload or drop a .pgn file. It is validated
  live ("Valid PGN · 24 half-moves · White: You · Black: Ply (Medium)") or
  the error is shown. A text with several games lists them to choose
  from, and saved games are listed underneath.
- **The viewer:** board, move list, navigation, Export PGN and Copy FEN.
  It is labelled "View game": Ply analysing the game is not part of Weeks
  8-9.

**Navigation:** a menu in the Play header on a phone; the canvas's nav
rail on a desktop. Both link Play, Saved games, Import PGN and About.

**Predictions:**
- **`fromsan` cross-check:** 0 differences against chess.js. Every corpus
  game parses, agrees with chess.js and round-trips; any exception is a
  bug in the parser or in the test.
- **Speed:**
  - a 1,000-game PGN text parses and checks in under 2 s on the laptop
    and under 10 s on the phone;
  - one game in under 50 ms on the phone.
- **Saved games:** a save takes under 50 ms; a list of 500 shows in under
  300 ms on the phone.
- **Browsing:** stepping through moves sends no engine command (a test
  counts them) and stays smooth while Ply thinks.
- **Size:** first-load JS on the Play page grows by under 15 KB gzipped.
- **Bench:** unchanged at 289,924. `fromsan` isn't on the search path.

**Scope change during Weeks 8-9 (the user's instruction: "design every
page like this", pointing at the canvas).** Besides the planned move
list, PGN, saved games and import, every page now follows the canvas:
- Home: New game, and Continue game for the game in progress, which is
  now kept on the device and resumed;
- Play at `/play/`;
- Analysis, with Ply analysing each viewed position for at most 15 s and
  a best-move arrow (the plan's "view only" was superseded by the
  canvas);
- Settings, applied on every page;
- the game-over modal;
- the engine loading and error screens;
- the nav rail on desktop, and a back arrow plus a menu on the phone.

**Not built:** the install and offline banners and the "Works offline"
labels wait for the PWA (Weeks 12-13). "Why?", Sounds and "Play like a
human" are shown as Coming soon, as on the canvas. The canvas's
loading-progress percentages aren't shown: the app can't measure them,
so the bar is indeterminate.

## Quality: tests in a real browser, budgets, layout, accessibility (Weeks 10-11)

The plan approved by the user, with their decisions: WebKit (iPhone
Safari) waits for the PWA in Weeks 12-13; the budgets as proposed, plus a
`ply.wasm` size budget and a total-transfer budget per page; a `?timing`
page for one measurement on the user's phone; and a short real-phone
check at the end, because CI's emulated Android doesn't replace a phone.

**First, a correction to the size report.** It adds up every script in a
page's HTML, including one 38.6 KB (gzipped) polyfill chunk marked
`noModule`. Chrome, Edge and Safari never download it, so every
first-load figure since Weeks 3-5 was about 38.6 KB too high. Real
first-load JS is about 140 KB (About) to 161 KB (Play). The report is
fixed first, and every budget starts from the corrected numbers.

**Playwright** (`@playwright/test`, a devDependency; the app doesn't grow).
- **What it tests:** the static export, served by `serve_export.py`
  (COOP/COEP are needed for the engine's threads). Locally it drives the
  installed Edge with one worker at Idle priority, so no browser download.
  CI uses Chromium.
- **Phones are emulated:** Chromium with a phone viewport and touch
  events. That is not a real phone; the end-of-phase phone check is.
- **Two full games against the real engine (CI only):**
  - one as White and one as Black, with Ply on Easy;
  - the test's moves come from a second Ply in Node at depth 8, so the
    test side should win;
  - every move goes through the UI: taps in one game, drags in the other,
    and the promotion picker for a promotion;
  - each game is checked through to the game-over modal and the autosave
    in Saved games.

  Easy is a fixed-depth search, so I expect the same game on every run,
  which keeps the test from being flaky. If no promotion comes up
  naturally, the helper prefers promoting when it can.
- **Smoke tests:**
  - every page (Home, Play, Analysis, Saved, Import, Settings, About), at
    360×640 and 1280×800;
  - each checks the page loads, its heading shows and there are no
    console or page errors; on Play and Analysis, that the engine is
    ready;
  - screenshots are uploaded as a CI artifact.

**Accessibility: axe** (`@axe-core/playwright`), inside the smoke tests.
- Every page, both viewports, dark and light themes, plus the game-over
  modal and the promotion picker while open.
- CI fails on "serious" or "critical" findings.

**Performance budgets** (CI fails when one is exceeded).
- **First-load JS per page:** the corrected size + 5 KB.
  - **Play: raised by 1.0 KB, 164.2 -> 165.2 KB** (2026-12-08, the
    user's decision). Play measured 163.8 KB before the Android work and
    164.0 KB after it, leaving 0.2 KB, so the next change to Play would
    fail on margin alone. Checked first that the website carries none of
    the Android app's code or text: lib/native.ts and
    components/AppUpdate.tsx are swapped for .web stand-ins in every
    build but the app's (next.config.ts), and none of the bridge's or the
    notes' strings is in out/_next. What is left is inert glue: Play's
    calls into the stand-ins and the state that lets it search again
    after a pause. Raised once, by a fixed amount, not to the new size.
  - **Play: raised by 1.0 KB again, 165.2 -> 166.2 KB** (2026-12-19, the
    user's decision). The browser-too-old check (lib/support.ts, the
    too-old texts and screen) took Play to 165.6 KB. Raised by a fixed
    amount, as before.
- **`ply.wasm`:** 234,230 bytes now (228.7 KiB) + 5% = at most 245,942
  bytes. The user remembered it as 221 KB; the build output says
  234,230 bytes.
  - **Re-set by the rule for the SIMD build (2026-12-19):** 251,449 bytes
    + 5% = at most **264,021** bytes. Before SIMD it was 245,185 bytes,
    already near the old budget after the NNUE code.
  - **Re-set by the rule with the net in ply.wasm (2026-12-19):** 646,292
    bytes (309.4 KB gzip) + 5% = at most **678,607** bytes. Play's and
    Analysis's total transfer likewise: 591.8 KB → **621.4**, 584.6 KB →
    **613.8** (the engine is 330.7 KB of each). The other pages don't load
    the engine and are unchanged.
- **Total transfer per page:** everything a page downloads to be usable:
  the HTML, JS (without the `noModule` chunk), CSS, the fonts it
  preloads, and on Play and Analysis the engine (`ply.js`, `ply.wasm`,
  the worker). Text files and the WASM are counted gzipped, since hosts
  compress them; fonts (WOFF2, already compressed) as they are. The
  budget is the measured total + 5%.
- **Lighthouse** (CI only): mobile preset with simulated throttling, which
  is Lighthouse's "cheap Android over slow 4G" profile (4× CPU slowdown,
  about 1.6 Mbps with 150 ms latency). Home, Play, Analysis and Saved get
  3 runs each, and the median counts. Budgets: LCP ≤ 2.5 s, TBT ≤ 300 ms,
  CLS ≤ 0.05.
  - **Saved: LCP ≤ 3.0 s** (decided 2026-12-07, after the first CI runs).
    - Saved's content (the list, or the empty state) depends on games
      stored on the device. They are read from IndexedDB, which can only
      happen after the page's JavaScript has run. So nothing but the
      header is in the HTML.
    - The other pages' main content is in the HTML. It paints before any
      JavaScript, at about 0.9 s.
    - On a real device the content appears 0.15 s after opening. Under
      Lighthouse's simulated slow 4G it is 2.64-2.76 s: the time to fetch
      and run Saved's 144.5 KB of first-load JS, of which 134.8 KB is the
      framework every page loads.
    - Ruled out:
      - Blocking Next's prefetches: no change.
      - Showing "No saved games yet" before the read: someone with saved
        games would briefly see a false message.
    - As with every budget, CI fails if Saved's median goes above 3.0 s.
    - The first CI run showed 5.0 s because the test server sent files
      uncompressed and Lighthouse simulates the network from the bytes
      sent. The server now gzips like Vercel.
- **Engine ready** ≤ 2 s on Play under 4× CPU throttling (Playwright,
  through the Chrome DevTools Protocol).

**Cuts.**
- First, a breakdown by module of what makes up the first-load JS.
- Code only Play or Analysis needs loads on demand: the game-over modal,
  PGN export and import, the depth graph and the promotion picker.
- React and Next.js themselves are the floor. Replacing them would be a
  rewrite and isn't proposed.

**Mobile layout review against the canvas.**
- **Screen sizes:**
  - 360×640;
  - 640×360 landscape;
  - 412×915, a large phone;
  - 360×800, roughly the user's Galaxy A05s;
  - 768 (tablet);
  - 1280 (desktop).
- **Automated checks:**
  - no page scrolls sideways;
  - on Play in portrait, the whole board shows without scrolling;
  - tap targets are at least 44 px.
- **By eye:** screenshots next to the canvas artboards, with a list of
  differences, go to the user before anything is changed.
- **Landscape:** if the canvas has no landscape artboard, I'll propose
  the desktop two-column layout for short landscape screens and show it
  first.

**The 39 ms legal-moves reading** (one sample on the phone, right after
Undo, against a prediction of under 30 ms).
- **The split:** the engine stamps its own time on each reply, which
  separates time spent in the engine from the main thread waiting.
- **When:** 200 positions each at rest, straight after Undo, and while
  Ply is searching.
- **Throttling:** 1×, 4× and 6× CPU slowdown. The median, 95th percentile
  and maximum are reported.
- **On the user's phone:** a hidden `/play/?timing` page runs the same
  measurement after one tap on Start and shows the numbers to report.

**Predictions:**

| What | Prediction |
|---|---|
| Real first-load JS | About ~140 KB, Play ~161 KB. The ~130 KB floor is React and Next.js |
| Cuts from loading on demand | Play −8 to −15 KB, Analysis −5 to −10 KB, others about 0 |
| Total transfer | Play and Analysis ~370–390 KB (about a quarter of it the WASM, gzipped). Home, Saved, Settings, About ~240–270 KB |
| Lighthouse, mobile | Performance ≥ 90 on all four pages; LCP 1.5–2.5 s; TBT under 200 ms (highest on Play); CLS about 0 |
| Engine ready, 4× throttle | 0.8–1.5 s |
| Full games | Both won by the test side by checkmate within 80 moves; at least one promotion; the same games on every run (0 flaky runs in 10 CI runs) |
| Legal moves | In the engine: under 1 ms. Round trip at 6×: median under 10 ms, 95th percentile under 30 ms. Any 30 ms+ readings come right after Undo, from the main thread re-rendering, not from the engine. On the phone: median under 10 ms |
| axe | 3–8 distinct issues, mostly light-theme contrast (muted text, the accent on a light background), maybe a board label; all fixed |
| Layout | 2–5 differences from the canvas at 360 px or in landscape; nothing broken at the sizes already checked |
| Bench | unchanged at 289,924. No engine change is planned |

**CPU and time.**
- **CI:** a new job, "web-e2e", uses the `ply-wasm` artifact, so the
  engine isn't built twice. About 8–12 minutes per push, all on GitHub's
  machines.
- **Locally:** the smoke tests and axe only, about 3–5 minutes per run,
  at Idle priority with one worker. The full games and Lighthouse run
  only in CI. Next builds keep the 2-CPU limit, about 1–2 minutes each.
  No engine builds, no matches.
- **Order:**
  1. this note;
  2. the size-report fix;
  3. Playwright and the smoke tests;
  4. axe and its fixes;
  5. the full games;
  6. the layout screenshots, for the user to review;
  7. Lighthouse and the budgets;
  8. the cuts;
  9. the legal-moves timing (the user is told when `?timing` is ready);
  10. the real-phone check, and LOG.

## Deploy and share: PWA, offline, Vercel, testers (Weeks 12-13)

Ply goes live as an installable app that works offline, and the college
chess club tries it. Plan approved 2026-12-07.

**What the plan has to respect:**
- **The engine needs threads** (`-pthread`, one pthread pool worker) and has
  no single-threaded fallback. So COOP `same-origin` and COEP
  `require-corp` must be on every response: online, from the offline cache,
  and on Safari. Without them `crossOriginIsolated` is false and Play shows
  the engine error.
- **`ply.js` and `ply.wasm` are built only in CI** and never committed.
  So Vercel can't build the site itself: deploys go out from GitHub
  Actions, after CI has built and tested everything.
- **Lighthouse 13.7 has no PWA category** (removed in Lighthouse 12) and no
  install audits. The "installability check passes" box needs another
  check (below).
- **The repo stays private.** It's under a personal account, which
  Vercel's Hobby plan can deploy. Vercel only receives built files.

**PWA:**
- **Manifest** (`app/manifest.ts`):
  - name and short_name "Ply";
  - `id`, `start_url` and `scope` all `/`;
  - `display: standalone`;
  - theme and background colours from the canvas's dark tokens.
- **Icons:**
  - the logo at 192 and 512 px, each as "any" and "maskable" (the logo
    inside the safe zone on the canvas background);
  - a 180 px `apple-touch-icon`.
  - Rendered once from the canvas's logo SVG by a script, and committed.
- **Service worker** (`public/sw.js`, hand-written):
  - **Precache:** a post-build script lists every file in `out/` (pages,
    segment files, JS, CSS, fonts, `ply.js`, `ply.wasm`,
    `ply-worker.js`, icons, manifest). The pieces are drawn in code.
  - **Versions:** the cache name holds a hash of that list. A new deploy
    fills a new cache; the old one is deleted when the new worker takes
    over.
  - **Serving:**
    - `/_next/static/*` and the engine: from the cache first;
    - pages: from the network first, falling back to the cache.
  - **COOP/COEP:** responses are cached exactly as the server sent them,
    and the Cache API keeps their headers. The worker never builds a
    response, and never caches a redirect.
- **The canvas's UI:**
  - "Update available": a toast on the phone and a banner on desktop.
    Reload tells the waiting worker to take over, then reloads.
  - Offline: the banner ("You're offline. Ply still works."), the nav
    rail's "Works offline" / "Offline", and Play's "Offline ready".
  - Install: "Install Ply" on the phone and the "Install Ply as an app"
    card on desktop.
    - On Android and desktop Chrome they use the browser's install
      prompt.
    - On iOS they show how to do it: Share → Add to Home Screen.
    - They're hidden once Ply is installed.
  - The engine screen's "Saving it for offline use" shows while the first
    cache fills.

**Installability check** (replaces Lighthouse's PWA category):
- **Chrome's own verdict:** in Playwright, Chromium's
  `Page.getInstallabilityErrors` (DevTools Protocol) must return no
  errors. This is the check Chrome runs before offering to install.
- **Explicit checks:**
  - the manifest's fields;
  - every icon loads, is a PNG of its stated size, and a 192 and a 512
    are maskable;
  - a service worker controls the page;
  - `prefer_related_applications` isn't true.
- **When:** in CI on every push, and against the live site after each
  deploy.

**Offline test** (Playwright, Chromium):
- Load once and wait until the service worker controls the page. Then turn
  the network off.
- Every page reloads, with `crossOriginIsolated === true`.
- The engine is ready on Play and Analysis.
- A full game is played to the end and saved (the helper engine runs in
  Node).
- On a real phone: install from the live link, turn on airplane mode, and
  play a full game.

**WebKit:**
- A Playwright `webkit` project in CI only: phone size, touch, the smoke
  tests and the full game as White (tapping).
- Failures are reported as found: threads/`crossOriginIsolated`, drag,
  IndexedDB.
- Playwright's WebKit on Linux isn't an iPhone. A real iPhone (install,
  offline) needs a club tester.

**Vercel** (Hobby; `ply-chess.vercel.app`, or the closest free name;
no custom domain):
- **`vercel.json`:**
  - COOP and COEP on everything;
  - `application/wasm`;
  - `/_next/static/*` immutable for a year;
  - HTML, `sw.js`, the manifest and the engine files (not hashed):
    `no-cache`.
- **Deploys from GitHub Actions** (`vercel deploy --prebuilt`), after
  every check has passed:
  - production from `main`;
  - a preview for each pull request.
  - Vercel's Git auto-deploys stay off: they would build without the
    engine.
- **Previews** are behind Vercel Authentication, so only the owner can
  open them. Production is public.
- **Secrets:** `VERCEL_TOKEN` is in GitHub's Actions secrets, entered
  there by the user, never in chat or in the repo. `.vercel/` is
  git-ignored.

**Post-deploy checks** (CI, live URL):
- headers (COOP/COEP on a page, a chunk, `ply.wasm` and `sw.js`;
  `application/wasm`; the cache rules; compression);
- the smoke tests with the engine ready;
- the installability check;
- the Lighthouse budgets.

A failure marks the run red. Rolling back is manual (Vercel, or a revert
push).

**Testers** (the college chess club):
- **Bug reports go to GitHub Issues** (the user's decision, 2026-12-14; the
  Google Form plan is dropped). About's GitHub card and the engine error
  screen's "report it on GitHub" link lead there; a report should give the
  app version and build shown in About.
- **Why a link:** a link doesn't affect COEP, and an embedded form would.
- **No strength claims:** no Elo or strength claims for the levels, in the
  app or in the club message ("Start on Easy or Medium and move up").

**Play Store:** written plan only, at the end of these weeks.
- a Trusted Web Activity (Bubblewrap);
- Digital Asset Links;
- the closed-test rule for new personal accounts: at least 12 testers
  opted in for 14 continuous days before production access.

**Phase 3 is done when:**
- a stranger finishes a game on a phone via the live link;
- the installed app works in airplane mode;
- the installability check passes;
- WASM bench = native bench (already in CI);
- a Playwright full game runs in CI.

**Predictions:**

| What | Prediction |
|---|---|
| Installability | No errors after 1–2 fixes (most likely an icon size or a missing manifest field) |
| Offline precache | 650–750 KB gzipped; a few seconds on 4G after the first visit |
| COOP/COEP offline | The offline test finds one header-related bug before it passes (a redirect, or the trailing slash); 60% |
| WebKit CI | Smoke tests pass on every page. The engine starts there: 70%. The full game passes: 60%. If not, most likely threads or touch |
| Live Lighthouse | Within budgets. LCP about 0.9 s (Saved 2.6–2.8 s). Transfer 5–10% smaller than locally (Brotli) |
| Live headers | Right on the first deploy except one cache rule; 50% |
| Engine ready, live, phone | First visit under 1.5 s on Wi-Fi; under 0.5 s once cached |
| Club | At least 3 members finish a game in the first week. 2–6 bug reports, mostly device-specific layout. At least one iPhone report, if anyone has one |
| Bench | Unchanged at 289,924 |

## The Android app: the web UI in a WebView, the engine native (NDK)

Ply for Android is the existing web UI (the Next.js static export, built for
Android) inside a WebView, with the Ply engine compiled natively for Android
with the NDK: the same C++ as the native and WASM builds. Everything is in
the APK: it works offline from the very first launch, with no website.

**The rule for every later phase.** All chess and AI logic lives in the C++
engine: rules, SAN and fromsan, and later NNUE, MCTS and explanations (PGN
too where practical). The website and the APK then get every phase at once,
with one UI. Nothing chess-specific is written in Kotlin.

### Rejected

- **A Trusted Web Activity (TWA).** Chrome showing the live site full
  screen: small, but its first launch needs the network (the service worker
  caches the app on that first visit), and the app is the website, not a
  self-contained build. (Had we used it: /.well-known/assetlinks.json with
  the signing key's SHA-256, and on the Play Store Google's app-signing
  key's too, or Chrome shows a URL bar.)
- **WebView + the WASM engine.** ply.wasm's threads need SharedArrayBuffer,
  which needs a cross-origin isolated page, and WebView can't be one. The
  spike (CI, 2026-12-07) served the real engine and a test page with
  COOP/COEP/CORP two ways: (A) WebViewAssetLoader at
  https://appassets.androidplatform.net/, (B) a small HTTP server in the app
  on 127.0.0.1. Both secure contexts, neither isolated, on every emulator:

  | Android | WebView | A | B |
  |---|---|---|---|
  | 14 | 113 | not isolated, no SharedArrayBuffer, engine silent 30 s | same |
  | 15 | 124 | same | same |
  | 16 | 133 | same (the engine's worker threw) | same |

  As predicted (Chromium's notes: WebView has no COOP support, and lacks
  the process isolation it relies on). A phone's newer WebView might
  differ, but the native engine is kept regardless: it is faster, and it
  works on older Androids too.
- **A Jetpack Compose rewrite.** Two UIs to keep in step through Phases
  5-8.
- **Capacitor.** Its local server doesn't let us set response headers
  without patching it, and we'd use none of its plugins: one activity and a
  WebView are enough.
- **A single-threaded WASM build.** A search would block the worker: `stop`
  could only mean the time limit, and Play's SAN and legal-move requests
  during a search would need a second engine.

### Architecture

1. **android/**: Kotlin, one Activity, one WebView; opens in Android
   Studio. Package com.ashikamaji.ply, app name Ply, an adaptive icon from
   maskable-512.png on #0d1110, the canvas colours for the splash screen
   (Android 12+ SplashScreen) and the system bars, edge-to-edge (the
   WebView padded by the bars' insets; the bars follow the app's light or
   dark theme, which the page reports), portrait and landscape.
2. **Web content**: a second export, built with
   NEXT_PUBLIC_PLY_TARGET=android (web/out-android), in the APK's assets,
   served by WebViewAssetLoader at https://appassets.androidplatform.net/:
   folders map to index.html, /play to /play/, HEAD answered. In this
   build: no service worker, no install, offline or update UI; the engine's
   transport is the native bridge; no cross-origin isolation check. The
   website build is unchanged.
3. **Native engine**: engine_core built by CMake with the NDK into
   libply.so for arm64-v8a (phones) and x86_64 (the emulator). No fork: a
   JNI entry point, engine/src/android_main.cpp, next to wasm_main.cpp,
   calling the same UCI::handle(). Its output: std::cout gets a stream
   buffer that collects each thread's characters until a newline, then
   queues the whole line (so two threads can't interleave lines even when
   a reply is written in pieces); Kotlin reads lines with a blocking
   nativeNextLine(), so the engine's threads never call into Java. CMake:
   an `if(ANDROID)` branch builds engine_core and libply.so only.
4. **Bridge**: the same contract as ply-worker.js (one UCI line in, output
   lines out), so ply-engine.ts gets only a new transport (NativeWorker).
   androidx.webkit's WebMessageListener ("PlyNative"), allowed for the
   appassets origin only; no global @JavascriptInterface. Commands run on a
   dedicated engine thread, never the UI thread; `go` returns at once and
   the search runs on the engine's own thread; output lines are posted to
   the page in order. legalmoves, san and fromsan answer during a search,
   as on the web.
5. **Lifecycle**: the engine lives at application level, and rotation
   doesn't recreate the activity, so the engine survives it. In the
   background the app sends `stop` and tells the page, which throws that
   bestmove away; on return Play searches again with the same settings,
   and Analysis resumes (otherwise Ply would play a cut-short move while
   you weren't looking). Process death: the game in progress comes back
   from IndexedDB, as on the web. If libply.so fails to load: the engine
   error screen. **Hash: default 32 MB, max 256.** The default is the
   web's, so the levels behave the same on both; 256 for long analysis
   (a phone has the memory, but Android kills large apps in the
   background).
6. **Android behaviour**: Back goes back in the app and exits from Home.
   PGN export: Android's "Save as" (Storage Access Framework); import: the
   file chooser (onShowFileChooser); the clipboard through the web API.
   Links leaving the app (GitHub and its Issues included) open in the
   browser. Saved games stay in the WebView's IndexedDB; Saved and
   Settings say "Saved games are stored in the app. Export them before
   uninstalling." **allowBackup="false"**: Android's automatic backup would
   copy the WebView's internals (IndexedDB) to Google Drive, and restoring
   them into another WebView version is unreliable; it would also put
   games in the cloud without the player choosing to, while About says
   they stay on the device. PGN export is the backup, and the note says so.
7. **Security**: JavaScript on; file and content access off; every request
   to another origin refused inside the WebView (no remote page can load;
   links open in the browser); WebView debugging in debug builds only; one
   permission, INTERNET, for the version check, which Kotlin makes (the
   WebView never reaches the network).
8. **Version check** (on by default): at most once a day, when online,
   Kotlin reads https://ply-chess-engine.vercel.app/version.json (version,
   commit, commit count) and sends nothing else; if the site is newer than
   the app's versionCode, the page says "A newer Ply is available. Ask for
   the new version." (text only: no public APK page).

A hidden page, /bench/, in both builds runs bench and shows nodes, ms and
nodes/s: Chrome on the live site gives the WASM numbers, the app the
native ones.

**The page's side (web/lib/native.ts).** One WebMessageListener object,
window.PlyNative; every message is a string whose first word says what it
is:

| Direction | Message | Meaning |
|---|---|---|
| page → app | `uci <command>` | one UCI line for the engine |
| page → app | `save <id> <json>` | Save as: `{"name","type","text"}` |
| page → app | `hello` | the page is listening (once per page load) |
| app → page | `uci <line>` | one line of engine output, in order |
| app → page | `engine-error <text>` | libply.so didn't load: the engine error screen |
| app → page | `saved <id> ok\|cancelled\|failed` | Save as finished |
| app → page | `update <versionName>` | the version check found a newer Ply |

NativeWorker gives ply-engine.ts the Worker interface it already uses, so
Play, Analysis and /bench/ don't change. One decision found while writing
it: Play and Analysis call quit() when they close, and the app's engine
outlives every page, so the page sends `stop` instead of `quit` (forwarding
it would end the engine for the next page). A new page's `uci` comes after
any earlier page's last replies, so their stray lines arrive before
`uciok` and are dropped.

version.json (the site only, not the app): `{"version": "0.3.0", "commit":
"abc1234", "commits": 412}`, written after `next build`; "commits" is the
same commit count CI gives the app as versionCode, so the app compares two
integers. Revalidated on every load (vercel.json). The app's export
(`npm run build:android`, web/out-android) leaves out sw.js, the WASM
engine and version.json; it keeps the manifest, which Next links from every
page.

The search thread's stack: Android gives a new thread about 1 MB (WASM
gets 2 MB, set explicitly; desktop Linux 8 MB). If the search needs more,
the search thread is started with an explicit 8 MB stack, in every build
(no fork); then native and WASM bench must still be exactly 289924 and
the protocol stress tests pass (the search itself unchanged: no SPRT).

**Measuring it (the user's check after stop point 2).** Bench passing
shows nothing about the worst case, so it is measured two ways, in the
debug APK only (CMake option PLY_STACK_PROBE; never in the release APK):

- *What a search really uses:* before each search, think() fills the
  thread's unused stack (between the guard page and its own frame, 16 KB
  clear of each) with a pattern; after it, the lowest word no longer
  holding the pattern is the deepest the stack went, callees of the
  deepest node included. Reported as "info string stack size S guard G
  used U headroom H think T maxply P" (bytes; T is how deep think()'s
  frame sits, so (U − T) / P is the cost of one ply). The instrumented
  test runs 40 s of go infinite on five sharp positions (Kiwipete,
  WAC.001, queens with open kings, a rook endgame full of checks, Fine
  #70) and fails if the headroom is less than the stack used.
- *The bound at ply 128:* the same build compiles with -fstack-usage; CI
  prints each ABI's frame sizes. The search ends at kMaxPly = 128
  (main search and quiescence share the ply count), so the worst case is
  about T + 128 × (the larger of alphaBetaRec's and quiescence's frames)
  + the deepest leaf (evaluation, move generation, SEE).

Rule: if the projected worst case leaves less than 2× (headroom under
the projected use), the search thread gets an explicit stack as above.

| | Prediction |
|---|---|
| Thread stack (bionic default) | ~1 MB (1024 KB less a signal stack) |
| alphaBetaRec / quiescence frame | 200-500 B each (move lists and PVs are vectors on the heap) |
| Used in 40 s searches (max ply 30-70) | 15-40 KB |
| Projected at ply 128 | 40-80 KB: over 10× headroom, no change needed |

### The app itself (Step 4): decisions made while planning it

- **Three more messages.** app → page `pause` (the app went to the
  background and is stopping the search) and `resume` (back in front);
  page → app `theme light|dark` (the theme the page shows, sent after
  `hello` and whenever it changes, for the system bars' colours and
  icons). No message for links: a link leaving the app is caught by the
  WebView (shouldOverrideUrlLoading) and opened in the browser.
  Ordering: `pause` is posted to the page before `stop` reaches the
  engine, so the stopped search's bestmove always arrives after `pause`.
- **Play, on `pause`:** the search's bestmove is thrown away (a counter
  of pauses, read when the bestmove arrives, not React state, which could
  update after the bestmove does), the clocks stop, and nothing searches
  while away. On `resume`: the clocks start again and Ply searches the same
  position with the same settings. **Analysis:** stops; on `resume` it
  analyses the position shown again. Neither is on the website: a
  browser tab in the background keeps searching as before.
- **The engine lives in the Application** (one EngineBridge for the
  process); the activity keeps the page's latest reply proxy and the
  reader thread posts every line to the main thread, which forwards it
  (lines with no page listening are dropped: a new page's `uci` comes
  first anyway). Rotation, resizing and the keyboard don't recreate the
  activity (configChanges), so the page isn't reloaded either. A
  dark-mode change does (found while building it: the WebView's
  prefers-color-scheme follows the activity's theme, values-night, which
  only a recreate applies); the page comes back at the same address.
- **Process death:** the page's address is kept in the saved instance
  state and reloaded; the game comes back from IndexedDB as on the web.
- **Assets:** web/out-android is copied into the APK under assets/web/ by
  a Gradle task (built in the android CI job with `npm run build:android`;
  a local build fails with a clear message if it's missing). One path
  handler for "/": `/x/` and `/x` serve `x/index.html`, a file serves
  itself, anything else 404.html with status 404; MIME types by
  extension (Next's `.txt` prefetch payloads included).
- **Other origins:** every request to a host other than
  appassets.androidplatform.net gets an empty 403 inside the WebView;
  navigations to them open the browser instead.
- **Back:** goes back in the WebView's history; on Home (path "/") or
  with no history it leaves the app.
- **Version check:** release builds with a commit count only: debug
  builds (the emulator's tests, which CI now builds with the real
  versionCode) and local builds (versionCode 1) never ask, so they never
  show the note.
  Otherwise at most once a day (the last check's time in
  SharedPreferences), off the main thread, 10 s timeouts; newer means the
  site's `commits` > the app's versionCode; the answer is kept, so the
  note shows from the next launch's `hello` onward without a new request.
- **Icon:** the adaptive icon's foreground is maskable-512.png, inset 12%
  so the maskable safe zone (the middle 80%) fits Android's 66 dp safe
  circle; background #1c2421 (found while building it: that is
  maskable-512.png's own background, so the inset shows no ring; #0d1110
  stays the splash screen's). The splash screen: the same icon on
  #0d1110 (core-splashscreen, so Android 8-11 get it too).
- **Pure Kotlin for the logic** (paths and MIME types, message parsing,
  the version decision, the Save-as request), unit-tested on the JVM;
  the Activity only wires them to Android.
- **The app's instrumented test** (AppTest, Espresso-Web taps,
  JavaScript reads): Home from the APK at the app's origin; a request to
  another origin refused; a game through the bridge; background and
  return during Ply's search; rotation keeps the activity and page; Back
  from Play to Home; the game resumed from storage; the activity
  recreated (as after process death); /bench/ 289924 through the WebView.
  Each test class runs in its own process (the Test Orchestrator), since
  libply.so's engine is one per process.
- **Release build:** R8 (minify and shrink resources), keeping
  NativeEngine's native methods by name (libply.so's JNI functions are
  found by name). Signed in CI from secrets (PKCS12, written to the
  runner's temporary folder for that step and deleted); unsigned, with a
  warning, when the secrets are absent. Artifacts: Ply-0.3.0-<count>.apk
  and .aab; a vX.Y.Z tag adds a GitHub Release with both.
- **File chooser:** any file (`*/*`): .pgn files often have no MIME type
  Android knows, and the page checks the text anyway.

| Step 4 | Prediction |
|---|---|
| Debug APK size (two ABIs, web content, no R8) | 8-12 MB |
| New Kotlin unit tests | ~25, all JVM |
| CI android job (web build added) | +2-3 min |
| First CI run of the app | at least one failure in the asset paths or the WebMessageListener's origin rule |

### Build, signing, releases (CI only)

GitHub Actions, reusing the tested web build (android target) and the
engine sources; pinned JDK 17, AGP, Gradle, SDK 35 and NDK r27 (LTS), with
caching. Outputs: a signed release APK (testers), an AAB (Play Store
later), a debug APK (testing). versionCode = the number of commits on main
(always increasing, one per commit); versionName "0.3.0 (abc1234)", as
About shows it. A tag vX.Y.Z creates a GitHub Release with the APK and AAB.

Signing key: made once on the laptop (2026-12-08, with Android Studio's
keytool: RSA 2048, 30 years, to 2056, PKCS12, alias "ply", certificate name
"CN=Ply" with no personal details, one long random password for keystore
and key), sent to GitHub secrets (PLY_KEYSTORE_B64, PLY_KEYSTORE_PASSWORD) without
being printed. The alias is in build.gradle.kts, not a secret: GitHub masks
a secret's value everywhere in the logs, and "ply" was in every other line. Its certificate's SHA-256 (public: it
is in every APK):
`9D:21:EB:13:36:26:B5:53:1D:7D:86:CD:89:B9:54:02:7D:21:C3:E3:AE:24:4E:A8:46:19:0F:0A:DB:BF:13:EE`.

**Where it lives (the user's decision, 2026-12-08, replacing the plan to
delete the laptop copy):** the key file and its password file stay on the
laptop in `C:\Users\Ashika Maje\ply-signing\` (ply-release.p12 and
passwords.txt), outside the repository, and are never deleted. The user
keeps one more backup of their own (Google Drive or a USB stick). No
restore check or deletion step. So they can never be committed: .gitignore
lists `*.p12`, `*.jks`, `*.keystore` and `passwords.txt`, and the local
pre-commit hook refuses any staged file matching those or under a
ply-signing folder (checked: a forced `git add -f` of a .p12 and of a
passwords.txt were both refused).

On the Play Store later, Google holds the app-signing key and ours becomes
the upload key.

### Tests

- Kotlin unit tests for the bridge (order of lines; nothing on the UI
  thread).
- Instrumented, on the CI emulator (API 34, x86_64): bench 289924 through
  the bridge; tools/wasm/protocol.mjs's stress checks ported (go infinite
  then stop, san and legalmoves fired into searches with every line whole,
  Hash changes, ucinewgame, bench during a search, quit mid-search);
  Espresso-Web: launch, "Your move.", a few moves through the UI, the game
  saved.
- Offline first launch: install, airplane mode, launch, "Your move."
- The web tests, and native bench 289924 in CI, stay green; a Playwright
  smoke test of the Android export with a fake bridge (the WASM engine in
  Node behind it).

### Predictions

| | Prediction |
|---|---|
| Release APK (two ABIs) | 4-7 MB (export 2.0 MB without WASM, libply.so ~0.6-1 MB per ABI, Kotlin and androidx ~1-2 MB after R8); AAB similar |
| Native vs WASM nodes/s on the phone (/bench/, median of 5 each) | 1.5-2.5x |
| Engine ready on the phone | < 300 ms after the page loads; "Your move." < 1.5 s from a cold launch |
| Cold start to first paint | 0.6-1.2 s |
| CI | Android build 8-12 min first, 5-7 cached; emulator tests +8-10 min |

Likely failure points: the search thread's stack (above); capturing
std::cout from two threads; the asset loader's paths (trailing slashes,
Next's HEAD prefetches); Espresso-Web and emulator boots (flaky); the
Save as and file chooser flows; background and return during a search.

## Later ideas

Not planned yet; each needs the user's decision before any design work.

- **Hint / "Ply's view on my turn"** (raised 2026-12-07, after the Weeks
  10–11 phone check; to decide together with "Why?" in Phase 7).
  - **The idea:** while it's your move, Ply searches your position, for
    example capped at 2 s and stopped when you move. The panel then shows
    a score and best line.
  - **Why not now:** a best line for your position is a hint. So Ply
    searches only on its own turn.
  - **Meanwhile:** after Undo the panel says "Undone. Ply will think
    after your move."
  - **Open questions:**
    - full strength or the strength you're playing;
    - clock games;
    - an opt-in switch, or a separate Hint button.

# Phase 4: NNUE evaluation

Written before any code (2026-12-14), from the plan the user approved with
these decisions: data generated on the laptop only (Idle, at most 2
threads, plugged in, resumable, started by the user); training on the
laptop's RTX 4050 only when the user says; a WASM build that requires SIMD,
with a clear "browser too old" message; shipped nets in the repo; the
hand-written eval kept behind an option. **Every SPRT or match, the full
data run, every training run and every release waits for the user's OK.**

## The network

- **Inputs: 768 features** = 12 piece types × 64 squares, one per piece on
  the board (at most 32 active). They are seen from **two perspectives**:
  White's as the board stands, Black's with the board mirrored top to
  bottom (square ^ 56) and the colours swapped, so each side sees itself
  as "us" moving up the board.
- **768 → 256, shared:** one weight matrix W1 (768 × 256) and bias b1 for
  both perspectives. Its output for a perspective is that side's
  **accumulator** A = b1 + Σ W1[f] over the active features f.
- **Concatenate:** the side to move's accumulator, then the other side's:
  512 values. **Clipped ReLU:** clamp each to [0, 1]. **Output:** one
  value, w2 · (512) + b2, the score from the side to move's point of view.
- **Size:** 768·256 + 256 + 512 + 1 = **197,377 parameters**.

**Incremental updates: why it is fast enough for alpha-beta.** A is a sum
of columns, so a move only adds and subtracts the columns of the features
it changes, in both perspectives:

| Move | Features changed (each perspective) |
|---|---|
| e2-e4 | 2: remove (White pawn, e2), add (White pawn, e4). From Black's mirrored view: remove (their pawn, "e7"), add (their pawn, "e5") |
| exd5 | 3: remove (pawn, e4), add (pawn, d5), remove (Black pawn, d5) |
| O-O | 4: king e1 → g1, rook h1 → f1 |
| e.p.; promotion; promotion with capture | 3; 2; 3 |

A tiny example with 4-wide columns: A = [10, -3, 7, 0]; e2-e4 removes
W1[P,e2] = [1, 2, 0, -1] and adds W1[P,e4] = [3, 0, 1, 1]: A becomes
[12, -5, 8, 2] with 8 additions instead of summing all ~30 columns again.
At width 256 a quiet move costs 2 × 256 additions per perspective (about
1,000 in all, 64 AVX2 instructions) against about 15,000 from scratch, and
the output is 512 multiply-adds. Unmake restores the parent's accumulator
from a stack (one per ply), it doesn't subtract.

**King moves need no refresh with these inputs:** a king move is an
ordinary 2-feature change. A full refresh is needed only when the inputs
depend on the king's square (experiment 3, king buckets); that path is
built then and tested against the incremental one.

## Quantization (integer inference)

| Tensor | Type | Scale |
|---|---|---|
| W1, b1, accumulator | int16 | QA = 255 |
| Clipped ReLU output | int16 in [0, 255] | QA |
| w2 | int16 | QB = 256 (first designed as 64; changed 2026-12-17, below) |
| Output sum | int32, plus b2 at scale QA·QB | QA·QB |

Centipawns = output × 400 / (QA·QB); 400 is the K of the training target
(sigmoid(score / 400)), so the net's units are the search's. The export
script checks the worst case of every accumulator lane (the 32 largest
|W1| in each column plus |b1|, at scale) stays inside int16, and that
512 · 255 · max|w2| stays inside int32; otherwise it refuses the net.

**QB = 256, not 64 (2026-12-17, the owner's decision).** On the pilot net
the rounding of w2 at 64 cost 4.8 of the 5.2 cp mean difference from
PyTorch (max 26.4), missing the prediction below; the error depends on
how many lanes are active, not on the size of the weights, so more
training wouldn't fix it. The same net at 256: mean 2.3 cp, p99 7.2,
max 11.7 on the same 10,000 positions. The worst-case output stays far
inside int32; int16 weights and int32 sums are unchanged, so is the speed.
Centipawns = output × 400 / (255 · 256).

**Export safety (as built):** the export fails, never wraps or saturates,
when a scaled weight or bias doesn't fit its type (W1, b1, w2 int16; b2
int32), when an accumulator lane's worst case could leave int16, when the
output's worst case (QA · Σ|w2| + |b2|, exact over all activations) could
leave int32, or on NaN or infinite weights. Each export reports the
margins (worst case, limit, headroom) and `settings.json` keeps them.

**Training clamps (the owner's rule):** after every step, W1 and b1 to
±32767/255 (about ±128.50) and w2 to ±32767/256 (about ±127.996), so each
weight fits its int16 once scaled. The clamps don't bound the sums: the
export's accumulator and output checks are what refuse a net that could
overflow (with clamps this loose a net could train into one; then the
fix is a tighter clamp, chosen then and logged).

## Four inference paths, identical results

Scalar C++ is the reference; AVX2 (the laptop), WASM SIMD128 (the website)
and NEON (Android) must give **exactly** the same integers. All four use
integer arithmetic only and nothing can overflow (checked at export), so
the order of additions can't change a result; the one rule is to use the
same clamp and never a saturating add in one path and a wrapping add in
another. Pair products go through `_mm256_madd_epi16`,
`i32x4.dot_i16x8_s` and `vmlal_s16`: int16 × int16 summed in int32.

**Tested in CI on every push:** each path against scalar, bit for bit, on
the same 10,000 positions and at every node of a fixed search: AVX2 on
`ubuntu-latest`, WASM SIMD in Node in the wasm job, NEON on GitHub's arm64
Linux runner (`ubuntu-24.04-arm`, free for public repos). The Android
emulator is x86_64 without AVX2 guaranteed, so Android x86_64 uses the
scalar path (also checked there); phones use NEON.

## The hand-written eval stays

`setoption name Eval value classic|nnue`. Until NNUE passes its SPRT the
default stays **classic** and the bench stays **289924**; when it passes,
the default flips and the bench gets a new number, logged. From then on CI
checks **both** numbers on native, WASM and Android (`bench 5` for the
default, `bench 5 classic` for 289924).

*As built (2026-12-19, after H1 at 10+0.1 and a positive 1+0.01 check):*
the default is **nnue** wherever the build has a net (native, Android);
the website's ply.wasm has none and stays classic until its own switch.
Commit messages carry **Bench: 246993**. Both numbers are checked by the
unit tests (native AVX2, arm64 NEON, WASM) and through the bridge on the
Android emulator (default 246993, then `setoption name Eval value classic`
for 289924). Instead of a `bench 5 classic` argument, classic is selected
with the option (CI's native-vs-WASM bench step sets it, since ply.wasm
benches classic). The `/bench/` page reads bench's `Eval :` line and checks
the number for the eval that ran.

## The net in the builds

- **Size: 197,377 values, about 386 KiB** (W1 and b1 int16, w2 int16).
- **Shipped nets** are in the repo as `nets/ply-<sha8>.nnue` (sha8: the
  first 8 hex digits of the file's SHA-256), embedded into every build by
  CMake; experiment nets stay in `chess-data`. The engine's `id name` and
  About show the net's sha8. Native builds also take `setoption name
  EvalFile` to try a net without rebuilding.
- **Website:** `ply.wasm` grows by the net. The service worker's versioned
  cache already revalidates the engine, so offline and updates need no
  change. Budgets: Play and Analysis transfer budgets raised by the
  measured amount, nothing else.
- **SIMD only on the website:** WASM SIMD needs Chrome 91+, Firefox 89+,
  Safari 16.4+ (the site already needs SharedArrayBuffer, Safari 15.2+).
  Before loading the engine the page checks `WebAssembly.validate` on a
  tiny SIMD module; if it fails, Play and Analysis show "Your browser is
  too old for Ply" with the versions above, instead of a broken page.
  Tested with a forced failure.
- **APK: assets considered, not chosen (for now).** The net once in
  `assets/` saves one copy (about 0.39 MB in the universal APK; nothing in
  the Play Store's per-device split), but adds a second load path (Kotlin
  reads the asset, hands the bytes to the engine before its first eval)
  that the other builds don't have, and the bench on the emulator would
  test a different path from the native one. Embedded in each ABI's
  library instead (native libraries are stored uncompressed: about +0.79
  MB for two ABIs). Revisited in Week 6 with the measured APK size.

### The net on the website: plan (2026-12-18, not built)

After the SPRT (H1), the owner asked for a plan before any build. Today the
website's ply.wasm has no net (`engine_net_none`) and no SIMD.

**How the net gets in: embedded in ply.wasm, as natively and on Android
(recommended).** The alternative, a separate `ply-<sha8>.nnue` the worker
fetches and hands to the engine, would let the engine start (classic) before
the net arrives and cache the net apart from the engine, but it is a second
load path that native and Android don't have, the same reason the APK
doesn't use assets. Embedded, `bench` in ply.wasm is the same code as
everywhere else and CI's "WASM bench = native bench" covers it unchanged.

**SIMD comes with it.** Scalar NNUE measured −68% nodes/s natively (LOG.md),
so the website switches only with `-msimd128` for ply.wasm, which needs the
planned "browser too old" check first (`WebAssembly.validate` on a tiny SIMD
module; Chrome 91+, Firefox 89+, Safari 16.4+). One change, in this order:
the check (tested with a forced failure), then SIMD ply.wasm, then the net,
then `Eval nnue` as the website's default.

**Size (measured on today's files):**

| | raw | gzip -9 |
|---|---|---|
| ply.wasm today | 234,230 B | 98,376 B |
| the net (ply-75ffcda4) | 394,788 B | 213,676 B |
| ply.wasm with the net (estimate) | about 630 KB | about 312 KB |

Brotli (what Vercel serves when the browser accepts it) is a little smaller;
measured at the build. Only Play and Analysis load the engine.

**Budgets** (`web/budgets.json`), by the existing rule (measured + 5%, set
on the real build, not on this estimate):
- `wasmBytes` 245,942 → the new raw size + 5% (about 660 KB);
- Play and Analysis `totalTransferKB` (389.9, 384.4) → measured + 5% (about
  +215 KB each); the other pages unchanged (they don't load the engine);
- `engineReadyMs` stays **2,000** at 4× CPU slowdown: the net is parsed
  once, lazily (`NNUE::embedded()`), at the first NNUE eval, not at load;
  instantiation copies 394 KB more. Measured in `e2e/perf.e2e.ts`; if it
  misses, that is a finding to report, not a budget to raise silently.
- Lighthouse LCP/TBT unchanged: the engine loads in a worker.

**Offline cache and updates:** no change to `sw.js`. Its version is a hash of
every precached file's content, so the new ply.wasm makes a new version: it
installs into a new cache whole or not at all, the page shows "Update
available", and the old cache is deleted on activation. A returning user
downloads the new ply.wasm once (about 312 KB gzip); offline keeps working
on the old version until they reload. The fixed 128 MiB WASM heap holds the
net twice (embedded bytes and the parsed copy, 0.8 MB) without change.

**Versioning:** the net's name (`ply-<sha8>.nnue`) is printed by `bench` and
goes into the engine's `id name` (e.g. "Ply (nnue 75ffcda4)") and About; a
new net is a new file name, a new ply.wasm hash and a new service-worker
version, so a page never runs one deploy's engine with another's net.

**Checks before it ships:** WASM bench = native bench for both evals (the
unit tests already do it for the net); the website's `/bench/` page shows
both numbers; nodes/s on the laptop's Chrome and the owner's phone (Chrome
and the app), against the prediction (−25 to −45%); a whole game offline;
Lighthouse and size budgets in CI.

*As built, step 1 (the check), 2026-12-19:* `web/lib/support.ts`.
`engineBlock()` gives "not-isolated", "too-old" or null. The Android app
(native engine) needs neither. The SIMD probe is a 31-byte module using
i8x16.popcnt; `WebAssembly.validate` failing or throwing counts as too old.
Play and Analysis start no engine when blocked. They show the engine screen
with "This browser is too old for Ply", the code ENGINE_UNSUPPORTED and the
versions needed (no "reload" advice). The check ships before the SIMD build,
in the order above, so from this deploy a browser without SIMD gets the
screen even though today's ply.wasm doesn't need SIMD yet. The forced
failure is tested in Vitest (`lib/support.test.ts`, a Play test) and in a
real browser (`e2e/smoke.e2e.ts`: `WebAssembly.validate` replaced before
the page loads; Play and Analysis show the screen and start no worker).

*As built, step 2 (SIMD ply.wasm), 2026-12-19:* `-msimd128` on every object
of the WASM build (engine, ply.wasm, the WASM unit tests). The per-file flag
on the NNUE test is gone, and that test now expects the engine's own path to
be "wasm-simd128". There's still no net in ply.wasm, so the website still runs
classic; SIMD reaches it only through LLVM's auto-vectorisation. Bench must
still equal native (CI). Size and speed are in LOG.md.

*As built, step 3 (the net in ply.wasm), 2026-12-19:* `ply_wasm` links
`engine_net`, so the Eval option and the net are in the website's engine,
with the engine's own default (nnue). The website still plays classic: the
page sets `Eval classic` before `uci` (`WEB_EVAL` in `lib/ply-engine.ts`),
and step 4 flips that one constant. The website's /bench/ starts on the
website's eval and offers NNUE. The app's page doesn't set it, so it runs
the engine's default (nnue), as on the phone. CI's WASM checks run bench
for both evals against native, and the protocol stress uses the nnue number.
Budgets get re-set by the rule from this build's measured sizes.

*As built, step 4 (NNUE the website's default), 2026-12-19:* `WEB_EVAL` is
"nnue". The engine's `id name` carries the embedded net's tag ("Ply (net
75ffcda4)") everywhere it runs; a build without a net is plain "Ply". About
lists "Evaluation network: ply-75ffcda4" under the credits, from
`web/lib/net.ts`, whose test fails if it differs from CMake's `PLY_NET`. The
service worker needed no change (a new ply.wasm is a new version, as planned).
Engine-ready before the flip, with the net in ply.wasm: median 968 ms at 4×
CPU slowdown (budget 2,000).

## Training data (Weeks 2-3)

**`datagen`** (C++, in the engine's tools): self-play, one game per thread,
**5,000 nodes per move** (deterministic: a node-limited single-threaded
search gives the same game from the same seed), TT cleared per game.
- **Openings:** 8 random legal plies from the start, kept only if a short
  search scores the result within ±200 cp; or the 500-position book.
- **Recorded:** every position of the game with the search's score and,
  at the end, the game's result.
- **Filtered:** the first 16 plies, positions in check, positions whose
  best move is a capture or a promotion (not quiet), |score| > 2000 and
  mate scores. **Adjudication:** a win when |score| > 2500 for 4 moves in a
  row; a draw after move 80 when |score| < 10 for 10 moves; otherwise the
  game's own rules (mate, stalemate, repetition, fifty moves, material).

**Format: 32 bytes a position.**

| Bytes | Field |
|---|---|
| 8 | occupancy bitboard |
| 16 | 4-bit piece codes, in square order of the occupied squares |
| 1 | side to move (bit 0), castling rights (bits 1-4) |
| 1 | en passant file + 1, or 0 |
| 2 | score, int16, centipawns, **from White's point of view** |
| 1 | result, **from White's point of view**: 2 White won, 1 draw, 0 Black won |
| 1 | halfmove clock |
| 2 | fullmove number |

**Point of view: White, for both the score and the result,** converted
from the search's side-to-move score when written. The trainer converts
both to the side to move. Tests: a round trip (position → record → FEN,
on 10,000 positions) and a **sign test**: positions where one side is a
queen up, with White to move and with Black to move, must give a large
positive score and a White win when White is the side ahead, and negative
and a Black win when Black is, in the file and after the trainer's
conversion.

**Readers** in C++ and Python (numpy), each tested on the same files.

*As built:* `engine/src/packed.h` and `tools/nnue/packed.py`. The score is
clamped to ±32767 (not -32768), so negating it can't overflow; the halfmove
clock is capped at 255 and the fullmove number at 65535. Tests:
`engine/tests/packed_test.cpp` (10,000 random-playout positions and special
FENs round-trip; the sign test on searched positions) and
`tools/nnue/test_packed.py` (records written by C++ read identically in
Python, a real shard decoded the same by both, `datagen gen` deterministic,
the sign test through `to_side_to_move`), run in CI.

*Node limit, as built:* `Search::searchNodes` stops at the end of the first
iteration past 5,000 nodes, or mid-iteration at the hard limit. With a hard
limit of 8 × 5,000 a move averaged about 14,900 nodes (the next iteration
costs 3-5 × the last); with 2 × about 8,800; with the hard limit **at
5,000 (the default)** about 5,100, which is what "5,000 nodes per move"
means. The score is always the last complete iteration's.

**Running it on the laptop** (`tools/nnue/datagen.py start | stop | status`):
- **Idle priority, at most 2 threads, never more.**
- **Shards:** each shard is a fixed seed range (for example 2,000 games),
  written to a temporary file and renamed when complete, so stopping at
  any moment loses at most the shards in progress, and `start` continues
  from the first missing one.
- **Starts only when the user runs it.** It pauses (stops its threads
  after the current game) and resumes by itself when:
  - the laptop goes **on battery** (Win32_Battery);
  - **other apps** use more than 30% of the CPU for a minute (total load
    minus our own processes);
  - the CPU **throttles:** our own positions per second fall below 80% of
    the run's own sustained level for 3 minutes, or Windows' "% Processor
    Performance" falls below 50%;
  - the CPU **temperature** can't be read without administrator rights
    (MSAcpi_ThermalZoneTemperature: access denied, checked 2026-12-14), so
    throttling stands in for it. Reading the real temperature would need
    LibreHardwareMonitor (administrator, a driver): only if the user wants
    it.
- **Status:** positions done of the target, positions per hour over the
  last 10 minutes, ETA, state (running, paused and why, stopped), shards
  done.
- **Pilot first: 100,000 positions** (about 10 minutes at 2 threads) to
  check the pipeline, the filters, the format and the speed.
- *As built:* shards of 250 games (about 20,000 positions); a pause
  suspends the worker processes (no CPU used, the game in progress is
  kept) instead of waiting for the game to end; the run directory holds a
  copy of the `datagen` binary with its sha256 and the engine commit, and
  `start` refuses to continue a run whose binary changed; the laptop is
  kept from sleeping only while workers run.
- **Then 15M positions in nightly chunks.**

**Validation split by game,** and identical positions (by hash) removed
across the split. (The Texel tuning had to split by opening because its
games reused a 500-opening book; random openings make games distinct.)

## Training (Weeks 4-5)

PyTorch on the RTX 4050 (6 GB), **only when the user says, laptop plugged
in**, with the GPU's temperature, power and load logged every 30 s
(nvidia-smi).
- **Loader:** the binary format decoded once into sparse feature indices,
  kept on the GPU (15M positions: about 1-2 GB); one CPU core.
- **Target:** λ · result + (1 − λ) · sigmoid(score / 400), from the side to
  move's point of view; **λ ∈ {0, 0.1, 0.25, 0.5}.**
- **Loss:** MSE between sigmoid(output) and the target. Adam, learning-rate
  decay, bf16 mixed precision, weights clipped to the quantizable range.
- **Reproducible:** pinned `requirements.txt` (torch, numpy), recorded
  seeds, and every net saved in `chess-data` with its settings, data
  shards, loss curves and git commit.
- **Choosing λ:** ~~by a short fixed-node match between nets, not by
  loss~~. **Replaced 2026-12-17 by the owner's rule, fixed before any
  result of the 8M sweep (λ = 0, 0.1, 0.25, 0.5, same seed and split):**
  1. **Primary:** the lowest validation loss on the **game-result target**
     (each net's MSE between sigmoid(output) and the result from the side
     to move's view, i.e. λ = 1 scoring), on the same validation positions
     for every net. (Each net's own-λ loss isn't comparable across λ: each
     is measured against a different target.)
  2. **Noise:** a paired bootstrap over **games** (2,000 resamples of the
     validation games, the same resample for both nets): if the 95%
     interval of (loss of the second − loss of the first) contains 0, the
     top two are within noise, and the one with **λ closer to 0.25** is
     chosen. If both are equally far from 0.25 (0 and 0.5), the primary
     order stands.
  3. **Games:** records carry no game number, but a shard holds whole
     games in order, so a new game starts where the fullmove number goes
     down or the number of pieces goes up. The detected count is checked
     against each validation shard's recorded number of games and
     reported. A missed boundary only merges two games into one cluster,
     which makes the interval wider, not narrower.
  4. The table reports all three common targets anyway (λ = 0, 0.5, 1),
     with each net's own loss, and the chosen net is proposed for the
     SPRT, which starts only with the owner's OK.

### Calibrating the output scale

The owner's decision (2026-12-18), before the first SPRT: a net trained with
λ > 0 learns the game result's scale, not the search's (the λ = 0.5 net's
queen was worth about 1,390 cp), and the search's margins were tuned on
centipawns that match the search scores. So **one multiplier k** per net,
fitted on the whole validation set and baked into the export (w2 and b2
times k; the first layer untouched):
- **Fit:** k minimises the mean of (sigmoid(k · eval / 400) −
  sigmoid(score / 400))², the scale the net was trained on, where a large
  score counts no more than its win probability. The least-squares slope
  through the origin in centipawns (|score| ≤ 1,000) is reported beside it
  as a check.
- `tools/nnue/calibrate.py` writes `nets/<name>-cal` (scaled model.pt, the
  net, the fit in settings.json); `compare.py` and `sanity.py` then run on
  it as on any net. If the first SPRT fails or is undecided, the λ = 0.25
  net is calibrated the same way (the owner's next step, after their OK).
- The search's margins are **not** retuned with it; their behaviour with
  NNUE evals is measured and logged (`eval_scale`, LOG.md).

## Inference in C++ (Weeks 6-7)

- **Export:** float → int16 as above, the scales in the file's header with
  a version and the sha8.
- **Accumulator stack** on make/unmake; null moves copy.
- **Tests:**
  - C++ = PyTorch within the quantization error on 10,000 positions
    (prediction below);
  - every SIMD path = scalar exactly (above);
  - incremental = from scratch at every node of a fixed search;
  - bench: a new number for NNUE, the same on native, WASM and Android;
    289924 for classic, unchanged.

*As built (pipeline, before any trained net):*
- `engine/src/nnue.h/.cpp` (load, refresh, add/remove a piece, the output
  layer), `nnue_simd.h` (AVX2, WASM SIMD128, NEON), `tools/nnue_eval`.
  Not in the search yet: the accumulator stack and `Eval classic|nnue`
  come with the integration.
- **File:** "PLYNNUE1", six uint32 (version 1, 768, 256, QA, QB, 400),
  W1 feature-major, b1, w2 (side to move's half first), b2: 394,788 bytes.
  The sha8 is the name's (`ply-<sha8>.nnue`), not inside the file, which
  can't contain its own hash.
- **WASM SIMD in CI before the website uses it:** only the NNUE test file
  gets `-msimd128`; `ply.wasm` stays SIMD-free until the site has its
  "browser too old" message. NEON runs on `ubuntu-24.04-arm`; each SIMD
  job fails if the SIMD test was skipped instead of run.
- **Tests:** SIMD = scalar on 12,000 positions with random nets whose
  accumulators go below 0 and above QA; incremental = refresh over 60
  random games; colour symmetry; the loader; the exported file through
  `nnue_eval` = the numpy integer reference, exactly; the integer output =
  the float pass with the rounded weights (to 1e-6).
- **Split by game = by shard** (a game never spans shards): validation is
  every 20th shard. Duplicates are removed within each side and across
  (validation loses positions also in training); the key ignores the move
  counters and the en passant file when no pawn of the side to move stands
  beside the double-pushed pawn.
- **NNUE in the search, as built (2026-12-18):**
  - **The board keeps the stack.** With a net attached (`attachNet`),
    `makeMove` pushes a copy of the top accumulator and the board's own
    `addPiece`/`removePiece`/`movePiece` (the functions that already update
    the Zobrist hash) update it, so captures, castling, en passant and
    promotions need nothing of their own; `unmakeMove` pops. **A null move
    neither pushes nor pops** (no piece moves; the output layer takes the
    side to move), not "null moves copy" as planned. Unmaking past the
    position the net was attached in (`repetitionCount()` walks back the
    game on a copy) refreshes instead. Without a net none of this runs and
    the classic bench is unchanged.
  - **One eval dispatcher** in search.cpp: the net's eval when the board has
    one, else the classic eval, for every eval in the file (the references
    too, so the exactness tests cover NNUE).
  - **UCI `Eval classic|nnue`,** default classic, listed only in builds with
    a net. The net is attached to each search's copy of the board and to
    bench's boards; the UCI board itself (legal moves, SAN) never has one.
    `bench` prints which eval it ran.
  - **Embedded:** `engine/nets/ply-<sha8>.nnue` becomes a C++ array at
    configure time (CMake, reconfigured when the file changes; a file of
    the wrong size is a configure error). Native builds, the Android
    library and the WASM unit tests have it; **the website's ply.wasm does
    not yet** (`engine_net_none`): it would grow by the net before the site
    uses it, and the site's SIMD needs the "browser too old" message first.
    The plan's ply.wasm growth comes with the website's switch. No
    `EvalFile` yet.
  - **Tests:** the board's stack = a refresh after every make, null move and
    unmake over 40 random games (castling, en passant, promotions counted);
    attached mid-game and unmade past it; the search with the net = the
    reference (static leaves to depth 3, quiescence to depth 2); and **both
    bench numbers in the unit tests**, so native (AVX2), arm64 (NEON) and
    WASM (scalar) all check them in CI; Android checks the NNUE bench
    through the bridge on the emulator.
  - `PLY_NNUE_SCALAR=ON` (CMake) builds without any SIMD, for measuring the
    scalar speed on the laptop.
- **Quantization error, a warning for the prediction:** on a random dense
  net (67% of lanes active) the rounding alone costs 23 cp on average, 15
  of them from w2's 1/64 steps (one step on a fully active lane is
  400/64 = 6.25 cp). The "mean ≤ 3 cp" prediction is tested on the trained
  pilot net, not changed.

## Measuring (Week 8)

- **SPRT:** NNUE vs classic, 10+0.1, bounds [0, 5], **cap 3,000 games:
  undecided means not merged.** On the laptop with sprt.sh's guards.
  Asked first.
- **Speed:** nodes per second, both evals, on the laptop (native), the
  website (Chrome) and the user's phone (the app and Chrome), on /bench/.
- **Phone-speed check (not a merge gate):** after the SPRT, about 1,000
  games at 1+0.01, to see whether NNUE still helps at speeds like a
  phone's. Logged. Asked first.

### The throttle guard: one policy for every match (2026-12-26)

Decided by the owner on 2026-12-26, before the rerun of the ply-432d1a6d
SPRT, after the first run turned out to have been treated differently from
the 512 SPRT (LOG.md, 2026-12-26). sprt.sh applies it; the numbers are its
defaults (SPRT_WARMUP_S, SPRT_WARMUP_GAMES, SPRT_LOW_PCT).

1. **Warm-up:** no baseline until the match has run **30 minutes and 200
   games**, whichever comes later.
2. **Baseline:** the guarded engine's (base's, by default) in-game
   nodes/s, from the PGN's node counts, over the **next 50 games**. Taken
   once per match.
3. **Samples:** then every **500 games**, the same measure over the games
   since the last sample.
4. **Low:** a sample **under 85%** of the baseline. A sample at 85% or more
   resets the count.
5. **Invalid:** **two low samples in a row.** The match stops and is logged
   as invalid; it isn't resumed. The owner decides on a rerun.
6. **Resume** (after a power or suspend stop, or the owner's pause): the
   match keeps its baseline, its low-sample count and its last sample's
   game (sprt.sh's .guard_state). The first sample after the resume spans
   the stop. A match that stopped before its baseline was taken does its
   warm-up again after the resume.
7. **The same in every match:** SPRTs, phone-speed checks and gauntlet
   chunks, whatever the result so far. A match of fewer than about 250
   games ends before it has a baseline: it's guarded only by the power,
   suspend and time-loss checks. Any change to these numbers is written
   here before the match it applies to, never during or after one.

**Superseded:** until 2026-12-26 the baseline came after 600 s and 50
games, a sample under 90% was low, and a resume took a new baseline. On
this laptop that 600 s baseline was 1.99-2.12M nodes/s, while hours of
load settled at about 1.4M (66-71%). The longer warm-up is meant to
measure the settled speed instead.

## Experiments (Weeks 9-10)

One change each, each SPRT-tested at the same settings and logged whatever
the result: (1) hidden size 128 / 256 / 512; (2) data generated by the
NNUE engine itself; (3) king-bucketed inputs (refresh on a bucket change).

### The plan (2026-12-19, before any of them)

**Shared settings.** The baseline is ply-75ffcda4 (λ = 0.5, calibrated),
NNUE's default since d89f6bf. Every candidate is trained and calibrated
the same way, and must pass, before any match: export margins, C++ =
PyTorch, AVX2 = scalar, the sanity check, and the bench recorded. Each
SPRT: candidate vs ply-75ffcda4, 10+0.1, [0, 5], cap 3,000 (undecided =
not merged), 2 games at a time, Idle, sprt.sh's guards, plugged in,
resumable. Measured rate: about 230 games an hour (543 games in about
2 h 20 min). So an SPRT takes 2.5 h for a clear +100, and **up to
13 h** at the cap: one or two nights. A winner also gets the 1+0.01
phone-speed check (about 1,000 games, about 3 h), asked for first. One
experiment at a time; each SPRT only after the owner's OK.

**1. Hidden size 128 and 512 vs 256 (first: no new data).**
- *Code:* the hidden size becomes a build option (`PLY_NNUE_HIDDEN`, 256 by
  default) in the engine, `train.py` and `export.py`. The file header
  already records it, and the engine refuses a net of the wrong size.
  Only the match binaries are built with 128 or 512; nothing ships
  unless one wins.
- *Data:* none new. The same 8M positions, split and seed.
- *GPU:* 128 about 40 s, 512 about 2-3 min a training run (256 took
  54 s), plus calibration. Minutes in all.
- *Net size:* 128 → 197,412 B; 512 → 789,540 B (256: 394,788). A 512 win
  would put ply.wasm at about 1.04 MB (about 520 KB gzip) and the APK at
  +0.8 MB, so its budgets need the owner's OK before the website takes it.
- *Speed (laptop, AVX2):* 512 about −25 to −40% nodes/s; 128 about +15 to
  +30%.
- *SPRTs:* 512 vs 256 at [0, 5]. 128 vs 256 is a speed trade, so it only
  matters if 128 loses little at 1+0.01 (phone speed): its SPRT runs at
  1+0.01, [−5, 0] (a non-regression test), only if the owner wants a
  phone net.
- *Prediction:* 512 ≥ 256 at 10+0.1: **45%** (lowered from 55%). λ = 0.5
  already overfit by epoch 4 on 8M positions, and a net twice as wide
  overfits sooner. 128 within 5 Elo at 1+0.01: 35%.

*As built (2026-12-19):* CMake `-DPLY_NNUE_HIDDEN=128|512` sets the
engine's `kHidden`; the size check on the embedded net follows it, and
`-DPLY_NET=` (empty) builds with no embedded net, for the tools that load a
net from a file. The Python pipeline reads the same `PLY_NNUE_HIDDEN`
(export.py; recorded in settings.json), and compare/sanity run the tools
in `PLY_BUILD_DIR`. The experiment builds live outside the repository
(chess-data/nnue/builds/h128, h512). The tests that need the shipped 256
net skip there; the rest pass at all three sizes (AVX2 = scalar on random
nets, the export's round trip and overflow refusals). At 128 the int16
limit on w2 alone keeps the output inside int32.

**2. Data generated by the NNUE engine.**
- *Data:* datagen with Eval nnue (ply-75ffcda4), the same settings (5,000
  nodes a move, the same filters and openings, a new seed), 8M new
  positions. About 354,000 positions an hour at 2 threads, Idle: **about
  23 h of running** (the last 8M took 4 days with pauses and
  throttling). 256 MB of shards; about 1 GB more feature cache.
- *Training:* two nets, the new 8M alone and the combined 16M (old +
  new), each at λ = 0.5 and 0.25 (more games mean more independent result
  labels, so a lower λ may now win). 4 runs, about 2-5 min each on the
  GPU. The sweep rule picks one.
- *SPRT:* the pick vs ply-75ffcda4.
- *Prediction:* helps: **65%**. The combined 16M beats the new 8M alone.
  The best λ moves down to 0.25: 50%.

**3. King-bucketed inputs (after 2: needs the data).**
- *Design:* 4 buckets by the side's own king square, mirrored left-right:
  768 × 4 inputs a side. The accumulator is refreshed when a king changes
  bucket (no cache of refreshes at first; measured). Feature indices stay
  int16.
- *Data:* 2's 16M; about 2 GB of feature cache in RAM.
- *GPU:* about 1.5-2× an epoch of 1; about 5-10 min a run.
- *Net size:* about 1.58 MB (hidden 256), 4× the input weights. ply.wasm
  would be about 1.8 MB (about 0.9 MB gzip) and the APK +1.2 MB: the
  owner decides those budgets before the website takes it.
- *Speed:* a bucket change costs a full refresh. About −5 to −15% nodes/s
  natively, more in endgames where the king walks.
- *SPRT:* vs the winner of 1 and 2 (or ply-75ffcda4), plus the 1+0.01 check.
- *Prediction:* helps: **50%** at 16M positions, more with more data.

**Order:** 1 (cheap: no datagen, GPU minutes, one or two SPRT nights);
then 2 (about 23 h of datagen first); then 3 (needs 2's data and a
budget decision). Every result is logged, failures included.

### Experiment 2 in detail (2026-12-22, after experiment 1, before any data)

**What experiment 1 changes.** At 7M training positions, 128, 256 and 512
reach the same validation loss (within noise). 512 lost on speed; 128 was
+6.7 ± 9.7, undecided. So the net seems limited by data, not width. That
makes more data the next test.

**The two ways to get more data:**

| | A: extend "main" (classic data) to 15M | B: a new 8M run by the NNUE engine |
|---|---|---|
| Code | none: `datagen.py start --run main --positions 15000000` continues from the first missing shard, same binary and settings | datagen gets `--eval classic\|nnue` (default classic, so old runs are unchanged) and links the embedded net; datagen.py records it in run.json (new runs only). Tests: an NNUE shard is deterministic; classic shards are byte-identical to today's. About a day of work, a -j 2 build |
| New positions | +7M (about 340 shards) | 8M (about 390 shards), new seed |
| Running time, 2 threads, Idle | **about 20 h** at 354,000 positions/h | **about 23 h** (5,000 nodes a move either way; NNUE nodes/s ≈ classic natively, so positions/h should match; checked on the first shards) |
| Laptop time | 3-4 nights of 6-7 h; the last 8M took 4 days with pauses | the same |
| Disk | +225 MB shards, +1.1 GB feature cache | +256 MB, +1.2 GB |
| What it tests | more data only | more data (combined 16M) and different data (8M alone vs the old 8M) |

**Both A and B:** about 43 h of running, 7 nights. Not proposed unless B
is unclear.

**Recommended: B alone.** It answers both questions in one data run:
- the new 8M alone vs the old 8M: the same size, a better player's scores
  and games;
- the combined 16M vs the old 8M: more data.

A answers only the first of these, for about the same laptop time.

**Training (GPU, minutes):**
- 256 at λ = 0.5 and 0.25 on: (i) the new 8M alone, (ii) the combined 16M.
  4 runs, about 2-5 min each, then calibration.
- Also, because of experiment 1: 128 and 512 on the combined 16M at the
  λ that gives the lower loss for 256 on the 16M (2 more runs).
- Exactly one of the 6 goes to the SPRT, by the selection rule below.
- The feature cache for 16M is about 2.4 GB of RAM (16 GB in the laptop).
- Validation: the old 19 validation shards stay validation. The new run's
  every-20th shards are added. Losses are reported on both, so the old
  numbers stay comparable.

**The selection rule (agreed with the owner 2026-12-23, written before any
training; the validation sets and equal weighting added the same day, after
the owner pointed out that one source alone would favour the nets trained
on it):**
1. **Candidates:** the 6 nets above, each calibrated the same way as
   ply-75ffcda4 and passing the usual checks (export margins, C++ =
   PyTorch, AVX2 = scalar, symmetry). A net that fails a check is out and
   logged.
2. **Measure:** the loss against the game result (λ = 1), after
   calibration, on two fixed validation sets:
   - **V_old:** the classic run's 19 validation shards (354,853 positions,
     4,748 games, as in experiment 1);
   - **V_new:** the NNUE run's every-20th shards.
   No candidate trains on either: the new 8M nets and the 16M nets leave
   out both. Every net is scored on exactly the same positions.
3. **The score gives each source equal weight:** S = ½ · loss(V_old) + ½ ·
   loss(V_new).
   - Each set's loss is the mean over its positions.
   - S doesn't depend on how many positions each set happens to have.
   - S favours neither a net trained on classic data nor one trained on
     NNUE data.
   - Both per-set losses are reported for every net, alongside S.
   - ply-75ffcda4 is scored too, for the record; it isn't a candidate.
4. **Lowest S wins.** For each other candidate, a paired bootstrap of the
   difference in S from the lowest.
   - It's stratified: each resample draws V_old's games from V_old and
     V_new's from V_new (2,000 resamples, seed 1).
   - If the 95% interval includes 0, that candidate **ties** with the
     lowest.
5. **Ties go to the smaller, faster net:** 128 before 256 before 512.
   Between tied nets of the same size, the lower S wins.
6. That one net is matched: no second pick, whatever the result.

**Match:** the pick vs ply-75ffcda4, 10+0.1, [0, 5], cap 3,000 (2.5-13 h).
A winner also gets the 1+0.01 phone-speed check, asked for first. Both are
asked for first.

**The laptop's power:**
- In the 128 SPRT, the laptop switched to battery three times, each at
  79-80% charge. The cause is unknown.
- The data runner pauses on battery and resumes by itself, so a data run
  survives this.
- A match stops; tools/when_plugged_in.sh can restart it.

*As built (2026-12-23):*
- `datagen gen --eval classic|nnue`. nnue attaches the embedded net to a
  copy of the board for each search, as the UCI engine does for "go". The
  shard's .json then names the eval and the net.
- Classic is the default. Two classic shards made before and after the
  change are byte-identical, .bin and .json.
- `datagen.py start --eval nnue` (new runs only) records the eval in
  run.json. Workers get `--eval` only for nnue runs, so the "main" run's
  older binary keeps working.
- Tests:
  - an NNUE shard is deterministic and differs from classic;
  - `--eval classic` = the default, byte for byte;
  - an unknown eval is refused;
  - worker arguments, old and new runs.
- **Speed, one thread, cool laptop, 12 games at 5,000 nodes, twice each:**
  - classic 769 positions in 3.3 s (1.95M nodes/s);
  - NNUE 1,315 positions in 4.5 s (2.21M nodes/s).
  - NNUE kept about 27% more positions per second. Its games were longer
    (110 kept positions a game against 64) and its nodes/s 13% higher.
  - A 12-game sample: the first shards of the run will give the real rate.
  - Scaling the classic run's sustained 354,000/h by 1.27: **about 18 h for
    8M** (17-23 h).

**Predictions (B):**
- Datagen speed with NNUE: 300,000-380,000 positions/h at 2 threads
  (written before the speed check above, which points to the top of this
  range or above).
- Kept fraction: 60-66% (the classic run's 63.8%). NNUE games are a little
  more decisive: white + black wins 70-78% (the classic run: about 70%).
- Training: the combined 16M gives the lowest validation loss on both
  validation sets: 70%. The new 8M alone beats the old 8M on the new
  validation set: 60%; on the old one: 40%.
- Best λ on 16M: 0.25: 50% (0.5: 40%).
- With 16M, 512's loss beats 256's beyond noise: 30%.
- SPRT, the pick vs ply-75ffcda4 at [0, 5]: H1 **50%** (lowered from the
  plan's 65%: at 7M, width didn't help, and doubling data in chess NNUEs
  usually gives a few Elo, not tens). Most likely +3 to +15 Elo.

*Phone-speed check for ply-432d1a6d (2026-12-27, written before it):*
- ply-432d1a6d vs ply-75ffcda4, **1+0.01, 1,000 games fixed** (no SPRT
  stop), the SPRT's binaries, openings_balanced.epd, 2 cores, Idle,
  plugged in, the usual guards and lock, and the written throttle policy.
- **The ship rule, read before the result:** *clearly negative* means
  the upper end of the 95% Elo interval is below 0. Anything else is
  positive or neutral, and ply-432d1a6d ships to native, Android and the
  website (bench 232118, budgets by the rule).
- **Prediction:** positive, smaller than at 10+0.1: +10 to +35 Elo, 70%.
  Neutral (the interval includes 0): 25%. Clearly negative: 5%. Both nets
  are the same size, so speed doesn't separate them; only the eval does.

*As built (2026-12-27):* the check gave +31.0 ± 19.3 (LOG.md), so
ply-432d1a6d is the shipped net: engine/nets/ply-432d1a6d.nnue (CMake
PLY_NET), embedded in native, Android and ply.wasm. NNUE bench **232118**,
classic 289924. The old net's file left the repo; it stays in chess-data.

### Experiment 3 in detail: king-bucketed inputs (2026-12-27, before any code)

**What experiments 1 and 2 change.** At 7M positions, a wider net (512)
didn't help. The NNUE data did, and adding the classic 8M to it made the
net worse (S 0.093523 against 0.092629). King buckets add 4× the input
weights, like 512 adds width, so data is the risk. The plan therefore
trains first on the data we have and asks the validation loss before any
match or any new data.

**Design.**
- 4 buckets by the perspective's own king square, after the usual
  mirroring for Black: rank 1 queenside (files a-d), rank 1 kingside
  (e-h), ranks 2-3, ranks 4-8. Inputs: 4 × 768 = 3,072 a side. No
  horizontal mirroring at first (it changes the feature set when the king
  crosses the d/e line, a second refresh trigger; measured later if
  buckets help).
- A king move into another bucket refreshes that side's accumulator from
  the board (no refresh cache at first; its cost is measured). Every other
  move updates incrementally as now. The other side's accumulator isn't
  touched.
- A build option, `PLY_NNUE_BUCKETS` (1 by default, 4 for the
  experiment), like `PLY_NNUE_HIDDEN`. The file header records the bucket
  count, and the engine refuses a net with the wrong one. The default
  build, its net and its bench don't change unless a bucketed net wins.
- Training: the cached feature indices (int16, 32 a side) stay as they
  are. The bucket is added on the GPU from the king's own feature in each
  row, so **no new feature cache** (nnue1's is 1.22 GB).

**Code (about 2-3 sessions, all tested before any training):**
- Engine: the feature index with the bucket; the refresh on a bucket
  change, in make and unmake; the header field; AVX2, NEON, WASM SIMD and
  scalar unchanged in shape (only the input rows grow).
- Python: the bucketed feature transformer in train.py, export.py's
  header, the reference evaluator, compare.py and sanity.py.
- Tests: incremental = refresh over random games, including every king
  bucket crossing and castling; AVX2 = scalar on random bucketed nets;
  export round trip; bucket 1 = today's net byte for byte. CI covers NEON,
  WASM and the Android emulator.

**Data:** none new for the first stage. nnue1 alone (6.9M training
positions), the same split, V_old and V_new as experiment 2, the leakage
check rerun.

**GPU:** two runs, λ 0.5 and 0.25 (λ 0.5 won both earlier sweeps). A
256 run on nnue1 took about 1.5-2.5 min; 4× input weights make the
optimizer's input step heavier: **about 3-6 min a run**, under 15 min in
all, with calibration. GPU temperature logged, as before.

**CPU:**
- The leakage check, calibration, compare and sanity: minutes.
- A speed check: bench nodes/s, bucketed vs ply-432d1a6d, one thread,
  twice each. A few minutes.
- If it earns a match: SPRT vs ply-432d1a6d, 10+0.1, [0, 5], cap 3,000,
  2 cores, Idle, the written guard policy: **about 7-13 h** (one or two
  nights). Then the 1+0.01 phone-speed check: about 30 min.
- If buckets need more data (below): a second NNUE data run with
  ply-432d1a6d, 8M positions, 2 threads, Idle: **about 18-23 h of
  running**, more with pauses. 256 MB of shards, 1.2 GB of cache.

**Gate before any match** (new, because of 512): the bucketed net's S must
be lower than ply-432d1a6d's **beyond noise** (the paired bootstrap's 95%
interval excludes 0). If not, there's no SPRT: the result is logged, and
the owner decides whether to make the second NNUE data run and retrain
(both runs then on 16M NNUE positions, the 256 retrained on the same data
so the comparison is fair).

**Net size and budgets:** 3,072 × 256 int16 input weights: about 1.58 MB
a net (now 394,788 B). ply.wasm about 1.83 MB (about 0.9 MB gzip, now
307.6 KB), the APK about +1.2 MB, engine-ready at 4× slowdown about +0.3-
0.6 s (now 815 ms, budget 2,000). The website's budgets are **the owner's
decision before the website takes it**; native and Android could ship
first.

**Speed:** about −5 to −15% nodes/s natively (refreshes on bucket
changes, more in endgames where the king walks; the larger input rows
cost cache).

**Predictions:**
- Bucketed S beats ply-432d1a6d's beyond noise on nnue1 alone: **40%**.
- If it does, SPRT H1: 55%; most likely +5 to +20 Elo.
- If it doesn't, 16M NNUE positions make it beat a 256 retrained on the
  same 16M: 50%.
- Speed: −5 to −15% bench nodes/s.

**Owner's OK needed before:** the training runs; the SPRT; the phone-speed
check; the second data run; the website's budgets.

**The owner's decisions (2026-12-28, before any code):**
- **The gate stands as written.** If the bucketed net fails it,
  experiment 3 is logged as "failed at the pre-registered validation
  gate; no SPRT". This is a deliberate deviation from the plan's SPRT for
  every experiment (Experiments, "The plan"): the 512 result showed that
  a match for a net that doesn't beat the shipped one on validation costs
  a night for little information.
- **No second data run** unless the owner asks for it.
- **If it passes and wins the match:** it ships to native and Android
  first. The website (a ply.wasm of about 1.8 MB) waits for the owner's
  decision on its budgets.

*As built (2026-12-28, code only, no training):*
- **Engine:** CMake `-DPLY_NNUE_BUCKETS=4` (default 1). `NNUE::kingBucket`
  maps the perspective's own king, mirrored for Black, to 0-3;
  `featureIndex` adds bucket × 768. The accumulator remembers the bucket
  each half was built for, and the incremental updates use it. In
  `makeMove`, a king that lands in another bucket rebuilds its own side's
  half (`refreshPerspective`, over the bitboards); unmake pops the stack as
  before. The net file's header says version 2 and 3,072 inputs, so a
  4-bucket engine refuses a plain net and the reverse. With 1 bucket the
  code compiles to what it was: the same file format (version 1), bench
  232118.
- **Python:** `PLY_NNUE_BUCKETS` for the whole pipeline, like
  `PLY_NNUE_HIDDEN`. The cached features stay in the 768 space;
  `export.bucketize` (numpy) and `train.bucketize` (torch, on the GPU) move
  each row into its own king's block, found from the row's own-king
  feature. The reference evaluator, the export and the training model use
  it; settings.json records the bucket count.
- **Tests:**
  - C++: the bucket map; feature offsets; make/unmake = refresh on a
    random net from positions where kings castle both ways and walk across
    the buckets (halves and buckets); the older incremental test now
    rebuilds a half on a bucket change, as the board does.
  - Python: bucketize on hand-made rows; torch = numpy; the file size and
    version.
  - The 4-bucket C++ (nnue_eval) equals the Python reference exactly on
    real datagen positions, for random nets.
  - Local: the default build 142/142; the 4-bucket build 137 passed, 5
    skipped (the shipped-net tests); pytest 56 passed at both.
  - CI: a 4-bucket build (Release) runs the NNUE unit tests and the Python
    pipeline against its tools.
- **Not done yet:** the training runs (owner's OK), the speed check (it
  needs a trained net).

**The selection rule for the two runs (the owner's, 2026-12-28, written
before training):**
1. Two 4-bucket nets on nnue1 only, λ 0.5 and λ 0.25, with experiment 2's
   split, seed (1) and settings (60 epochs at most, patience 5), each
   calibrated the same way. The leakage check is rerun first.
2. Both are scored on V_old and V_new; S = ½·loss(V_old) + ½·loss(V_new),
   the λ = 1 loss after calibration, as in experiment 2.
3. **Exactly one goes on: the lower S.** No tie rule; the other is
   reported and dropped.
4. **The gate:** that net passes only if its S is lower than
   ply-432d1a6d's **and** the stratified paired bootstrap's 95% interval
   of the difference (2,000 resamples, seed 1) excludes 0.
5. Fail: logged as "failed at the pre-registered validation gate; no
   SPRT". Pass: the match only after the owner's OK.
6. Reported either way: the full table, both nets' checks (export
   margins, C++ = reference, C++ vs PyTorch, sanity), the verdict, and the
   bucketed engine's nodes/s against ply-432d1a6d's.

*Result (2026-12-28):* **failed at the pre-registered validation gate; no
SPRT.** The pick (λ 0.25, ply-74747772) had S 0.093243 against
ply-432d1a6d's 0.092629: worse, +0.000614 [+0.000414, +0.000819]. Better
on training data, worse on validation: 4× the input weights overfit 6.9M
positions. Speed −2% (noise). LOG.md has the table and checks. The code
stays behind PLY_NNUE_BUCKETS = 1.

## Predictions

| What | Prediction |
|---|---|
| Pilot | 100,000 positions in 8-15 min at 2 threads; 55-70% of recorded positions kept by the filters |
| *Measured before the pilot (2026-12-14, 4-game shards, one thread, Idle)* | *about 38 kept positions/s per thread at 5,000 nodes (about 300k nodes/s), 56-65% kept: the pilot ≈ 22 min at 2 threads, the 15M ≈ 55 h ≈ 8-9 nights of 6-7 h. The 30 thread-hours assumed about 139 positions/s per thread, 3.6 × too fast: the estimate wasn't checked against Ply's real speed (bench: 256k nodes/s). Wrong; the pilot measures it properly.* |
| *Pilot, measured (2026-12-14): 103,415 positions, 1,250 games, 16 min* | *63 kept positions/s per thread on average (51-79 by shard; the smoke shards' 38/s was a 4-game sample at a lower node rate), 5,113 nodes a move, 63.8% of searched positions kept; no pauses. The 15M ≈ 35 h at 2 threads (29-41 h), 5-6 nights of 6-7 h.* |
| Full data | 15M positions = about 230,000 games ≈ 30 thread-hours (25-40); at 2 threads, Idle, sustained speed: **18-22 h of running ≈ 3 nights of 6-7 h** (4 if the laptop is in use or throttles) |
| Data size | 15M × 32 B = 480 MB |
| Training | 25-40 min a run (about 100 epochs); the λ sweep ≈ 2 h; GPU under 80 °C |
| Best λ | 0.1-0.25 |
| C++ vs PyTorch | mean |difference| ≤ 3 cp, max ≤ 15 cp on 10,000 positions |
| SIMD = scalar | exact on the first try on AVX2 and NEON: 70%; WASM 70% (the likeliest bug: lane order in the dot product) |
| Speed, laptop (today 1.74-1.86M nodes/s) | scalar −45 to −60%; AVX2 −15 to −35% |
| Speed, website and phone | −25 to −45% |
| Net file | 386 KiB raw; 250-320 KB with Brotli; hidden 512 ≈ 770 KiB |
| Website | ply.wasm +250-320 KB on the wire; engine ready at 4× slowdown +100-250 ms (the 2.0 s budget holds) |
| APK | +0.79 MB (two ABIs), about 3.75 MB |
| First net vs classic, 10+0.1 | H1 within the 3,000-game cap: 70%; median +100 Elo (−50 to +250) |
| Phone-speed check, 1+0.01 | NNUE still ahead: 65%; smaller margin than at 10+0.1 |
| Experiments | hidden 512 ≥ 256: 55% at 10+0.1 (slower); NNUE-generated data helps: 65%; king buckets help: 50% (more data needed) |

## Phase 4 is done when

- [x] NNUE beats the hand-written eval by a confirmed margin (SPRT H1);
- [x] C++ = PyTorch on 10,000 positions (within the stated error; see the
  LOG's Phase 4 summary for the shipped net's measured figures);
- [x] all three SIMD paths = scalar exactly;
- [x] the three experiments are logged, failures included;
- [ ] the user can explain incremental updates and quantization from
  memory. **Open: the owner's.**

**Status (2026-12-28): Phase 4 is complete except the last item, which is
the owner's.** Shipped: ply-432d1a6d (bench 232118) in native, Android and
the website. The king-bucket code (experiment 3) stays in the engine and
the Python pipeline, **off by default (PLY_NNUE_BUCKETS = 1), tested in CI**
by a 4-bucket build. The hidden-size option (PLY_NNUE_HIDDEN) likewise.
LOG.md, "Phase 4 (NNUE) summary", has every result.

# Phase 5: Human-like move prediction (plan, 2026-12-28; nothing run)

Written before any data, code or training. Every heavy job (downloads,
data runs, training, engine runs over the test set, matches) waits for the
owner's OK. No accuracy claim beyond what is measured.

## Prior work (read for ideas; no code or weights used)

- **Maia (2020):** R. McIlroy-Young, S. Sen, J. Kleinberg, A. Anderson,
  "Aligning Superhuman AI with Human Behavior: Chess as a Model System",
  KDD 2020, arXiv:2006.01855.
- **Maia-2 (2024):** Z. Tang, D. Jiao, R. McIlroy-Young, J. Kleinberg,
  S. Sen, A. Anderson, "Maia-2: A Unified Model for Human-AI Alignment in
  Chess", NeurIPS 2024, arXiv:2409.20553.
- **Their code and weights are not used.** Maia's repository is GPL-3.0
  and Maia-2's is MIT; this repository is all rights reserved. Only ideas
  from the papers, cited here; every line of Ply's code is written here.
- The authors' repository also points to a later "Maia-3" (2026) that I
  haven't read. It is read before any novelty claim in the technical note.

**What the papers report** (as read from the arXiv HTML; some figures came
through an extracted summary and are checked against the PDF before the
technical note cites them):

| | Maia (2020) | Maia-2 (2024) |
|---|---|---|
| Data | Lichess 2016-2019; test month December 2019 | Lichess up to November 2023 (rapid), test December 2019 and 2023 |
| Filters | both players in the same 100-point band; no bullet; first 10 plies skipped; moves with under 30 s left dropped | the same 10-ply and 30 s rules; bots and unrated games dropped |
| Size | about 12M games per band, one model per band (9 bands, 1100-1900) | 169M games, 9.1B positions, one model |
| Model | residual CNN, 6 blocks × 64 filters, the last 12 plies as input; no search | ResNet + attention (23.3M parameters); both players' rating bins as embeddings; policy, value and auxiliary heads |
| Top-1 accuracy | about 46-53% by band (each model peaks near its own band); Stockfish 33-41% at depths 1-15; Leela up to 46% | 51.7 / 54.2 / 53.9% (under 1600 / 1600-2000 / over 2000) |
| Clock | a filter only | a filter only |
| Blunders | a separate classifier: up to about 72% accuracy with game metadata | accuracy by move quality; no blunder-timing model |

## The lead research question (the owner chooses)

1. **(a) One rating-conditioned model vs separate models per band.**
   Feasible, but Maia-2 has already answered it at scale: a unified model
   wins. Here it would be a replication at about 1/30 of their data.
   *Novelty: low. Feasibility: high.*
2. **(b) Predicting when a human blunders.** Maia (2020) already trained
   blunder classifiers (board plus metadata). New ground would need a
   twist, such as the clock. Labels need an engine evaluation of every
   test position: CPU time on the laptop. *Novelty: medium. Feasibility:
   medium.*
3. **(c) Does the time left on the clock improve move prediction?** Both
   papers use the clock only to **drop** positions (under 30 s). Neither
   feeds it to the model, so neither can say how play changes under time
   pressure, which is where club players make most of their mistakes.
   The data is free (every Lichess move since 2017 has [%clk]). The
   experiment is clean: the same model and data with and without clock
   inputs, and with and without the 30 s filter. *Novelty: the highest of
   the three, pending Maia-3. Feasibility: high (no extra labels).*

**Recommendation: (c) as the lead, with (b) as its second analysis.** The
blunder-AUC evaluation (Weeks 10-11) then asks the natural follow-up:
does the clock input also tell *when* a blunder is coming? This answers
the roadmap's blunder item without a second research project. (a) is
answered on the side by the design below (one conditioned model), not as
the question.

The plan below assumes (c). If the owner picks (a) or (b), only the model
inputs, the experiment matrix and the labels change.

## The owner's choice and the wider literature (2026-12-28)

**Chosen: (c) the clock, with (b) as its second analysis: does the clock
also predict when blunders happen?**

**Literature check, before any novelty claim.** The clock question is
**not new**. Ply's study is framed as **replicate and extend**.

| Work | Clock as a model input? | What it found on time |
|---|---|---|
| Maia (KDD 2020), Maia-2 (NeurIPS 2024) | no: drop moves with under 30 s left | — |
| ALLIE, "Human-aligned Chess with a Bit of Search" (Zhang, Jacob, Lai, Fried, Ippolito; ICLR 2025, arXiv:2410.03893) | no: a time-control token; think time is a predicted *output* | 55.7% top-1 (blitz 2022, under-30 s moves out of the test) |
| Maia-3, "Chessformer: A Unified Architecture for Chess Modeling" (Monroe, Eilender, Chalmers, Tang, Anderson; arXiv:2605.19091, 2026) | no: low-clock positions filtered in training and test | 57.1% top-1 (79M) on ALLIE's test set |
| **Otter**, "A Time-Aware, History-Conditioned Human Chess AI" (T. Kumar S; arXiv:2608.05206, preprint, Aug 2026) | **yes**: remaining / base and increment / base through a small MLP (opponent clock listed in one table, not in the method text) | rapid 2024: history + time 55.23% against history alone 52.85% (+2.4 points, no intervals, no clock buckets) |
| **Temporal Conditioning for Human Behavioral Cloning in Chess** (Dziwniel, Lu; arXiv:2611.33106, preprint, Nov 2026) | **yes**: base, increment, both clocks (log scale) and the last 8 plies' think times; low-clock positions kept | +0.73 points overall [0.69, 0.77], rising to **+2.45 [2.14, 2.72] under 5% of the base time**; the time-blind model plays 14.9 CPL too strong in time trouble; blunder rate matched in time trouble (11.4% against humans' 11.6%) |

Also seen, not peer-reviewed or small: student projects that predict
blunders from clock features; a 2026 Scientific Reports study of time
pressure and errors in elite blitz (39,922 positions). Maia (2020)
trained blunder classifiers from the board and game metadata (up to
about 72% accuracy), without clock inputs.

Figures from the papers were read from their arXiv HTML, partly through an
extracted summary. They're checked against the PDFs before the technical
note cites them.

**So the effect itself is replicated here, not discovered.** What none of
the papers report, and Ply's study adds:
1. **Blunder prediction with and without the clock**, as an AUC on the
   same positions. Temporal Conditioning reports blunder *rates* and
   CPL, not a predictor's AUC.
2. **Calibration by clock bucket** (reliability, ECE): none report it.
3. **The 30 s filter trained on and off** with the same model: none do.
4. **A small CNN** (6 × 64, under 1M weights), which a phone can run,
   against 15-79M-parameter networks.
5. **Top-1, top-3 and top-5 with intervals, a human-consensus ceiling,
   and a depth-limited engine baseline** on the same positions.

Any claim in the technical note is limited to these, with the earlier
work cited for the effect.

## Design decisions (the owner's, 2026-12-28)

- **The same test positions for every run** (and for Ply's baselines).
  Every number is reported overall, per band, and per clock bucket of
  the mover's time left before the move: **> 60 s, 30-60 s, < 30 s, < 10
  s** (< 10 s is part of < 30 s; 10-30 s is reported too, so the buckets
  also partition).
- **One rating-conditioned model per run** (three runs: the matrix
  below). Rating is an input; there are no per-band models.
- **Cross-band table (the owner's decision):** **"rating-conditioned on
  X, tested on band Y"**. Each run's one model is given rating X (both
  players set to band X's centre) and tested on band Y's positions. This
  is the main study's table, worded this way in DESIGN, LOG and the
  technical note. It is not Maia's per-band table.
- **Optional extra, after the full data run, the owner's OK first:** five
  per-band no-clock models, each trained on its own band only (about one
  run's GPU time in all). They give the literal "trained on X, tested on
  Y" table and check Maia-2's finding that one conditioned model beats
  per-band models, on the same test positions.
- **Players appear in both months.** The split is by month and game: no
  game is in both, and the extractor keeps each game's Lichess id to check
  that. The same people play in both months, so the test measures new
  games, not new players. Maia, Maia-2 and the clock papers split the
  same way.

**The clock encoding (exact, written before any training):**
- From [%clk], which Lichess writes after each move as the player's time
  left once the move is made (increment included):
  - `t_mover` = the mover's time left before the move: their previous
    move's [%clk], or the base time on their first move.
  - `t_opp` = the opponent's time left at that moment, the same way.
  - `spent` = t_mover − (this move's [%clk]) + increment, at least 0.
    Kept for analysis, not a model input: it would leak the move.
- Model inputs (the clock runs), from the time control `base + inc`
  (seconds):
  1. `t_mover / base`, clipped to [0, 2] (increments can lift it above 1);
  2. `t_opp / base`, clipped the same way;
  3. `inc / base`;
  4. `log(1 + t_mover) / log(1 + 1800)`: absolute time.

  The buckets are absolute (10 s is time trouble at any base), so one
  absolute input sits beside the relative ones.
- In the no-clock runs these four inputs are zero. Nothing else differs.
- Games with base 0 (e.g. 0+5, which Lichess may count as blitz) are left
  out, since the ratio has no meaning there.

**Rating inputs:** the mover's and the opponent's ratings, `(r − 1500) /
400`, as scalars. The cross-band table changes them.

## Accuracy reporting (the owner's rules)

- **Top-1, top-3 and top-5 always together, each with a 95% interval**
  (bootstrap over test games, since positions within a game are
  correlated). They sit next to Ply's baselines at depths 1-10 on the same
  positions.
  - Ply's top-3 and top-5 use the engine's **MultiPV** option (added
    2026-12-28, the owner's OK; off by default, bench unchanged at 232118).
    UCI `setoption name MultiPV value k` (1-10). At each depth, line i is
    the best move with lines 1..i-1 left out of the root, searched with
    last depth's line i as its guess (aspiration window and first move);
    the lines are then sorted best first, and bestmove is line 1's move.
    A restricted root's score is not stored in the hash table (it isn't the
    position's value); every node below the root is stored as usual. A
    depth stopped partway keeps the last complete depth's lines. With
    k = 1 the code path is the ordinary search, byte for byte. Cost: about
    k times the root search per depth, so top-5 runs are slower than
    top-1 runs at the same depth.
  - Ply runs top-1 on the full test subset, and top-3/top-5 (MultiPV 5) on
    a smaller subset if the CPU estimate calls for it. The owner's OK first.
- **A human-consensus ceiling:**
  - Take positions seen at least 20 times in the band's data, keyed by the
    board, side to move, castling and en passant, clocks ignored.
  - For each occurrence of such a position, predict the move most often
    played in the other occurrences (leave one out).
  - That hit rate is how well "the crowd's favourite" predicts a person
    with no clock or identity. The model's top-1 is reported on the same
    subset beside it.
  - These positions lean towards openings and common structures (after
    ply 10). That bias is stated.
- **Sanity alarm:** if any model's top-1 is **above 65%**, overall or in
  any band or bucket, nothing is reported. First it's checked for leakage:
  - game ids in both months;
  - test positions duplicated in training;
  - a field that encodes the move.
  The check is logged.

## Weeks 3-4: data (laptop, low CPU)

**Source:** the Lichess open database (standard games, CC0: "use them
for research, commercial purpose, publication, anything you like"). One
month for training, **a different month** for the test set:
- training: **2026-10**;
- test: **2026-11**.

These were the latest listed on 2026-12-28 (each about 30-31 GB as .pgn.zst,
about 95M games; about 7× that uncompressed). The two months share
players, as Maia's did; the split is by month, so no game is in both.

**Never stored whole:** `curl` → `zstd -dc` → a C++ filter, in one pipe.
The download stops when every band's quota is filled (a partial .zst
decompresses fine). Nothing but the extracted records is written.
**Disk: 119 GB free today.** The pipe needs none of it; the records need
about 3 GB at the full size.

**The C++ extractor** (`engine/tools/human_extract.cpp`, a new tool):
- It reads PGN headers first and skips the game's moves unless every
  filter passes. Header filters, all from the PGN tags:
  - Event "Rated Blitz" or "Rated Rapid" only;
  - no "BOT" title on either side;
  - Termination "Normal" or "Time forfeit" (abandoned games out);
  - both ratings in the same band: 1100, 1300, 1500, 1700, 1900 ± 50.
- Moves are parsed with **the engine's own SAN code** (`toSan` and the
  `fromsan` logic in uci.cpp, moved into a small shared module; uci keeps
  using it). There is no python-chess anywhere.
- Plies 1-10 are skipped. The clock filter (under 30 s left) is a flag:
  the records keep every position and its clock, so both versions come
  from the same data.
- **Record** (48 bytes): the board in the NNUE record's 32-byte layout,
  the played move (2 bytes), both ratings, both clocks before the move
  (seconds), the base time and increment, the game result, ply, band.
- Shards of 10,000 games per band. It's resumable (a state file holds
  the byte offset reached and each band's count), Idle priority, 2
  threads at most (decompress + parse), and it pauses on battery as
  datagen does.
- Tests: a hand-made PGN with every filter case, SAN round trips
  (castling, promotion, disambiguation, en passant), clock parsing,
  resume after a kill, and records equal to a reference reading.

**How many games pass:** unknown until measured. A guess: 0.5-1.5% of a
month's games per band, which means 0.5-1.4M games per band per month.

**Pilot first:**
- 1-2M positions per band, for 5 bands, plus a test set of 10,000 games
  per band from 2026-11.
- Reads about 5-15% of the 2026-10 file (about 2-5 GB downloaded) and
  about 2-3% of 2026-11.

**Then the full run:**
- 10-12M positions per band (about 300-400k games each).
- Reads most of 2026-10, or all of it. If the rare bands (1100 and 1900)
  run short, the plan stops and asks. It doesn't take a second month
  without the owner's OK.

**Time and CPU** (where: the laptop, Idle, 2 threads, plugged in):

| Job | Download | CPU | Wall time (estimate) |
|---|---|---|---|
| Pilot | 2-5 GB | zstd + header scan of about 15-35 GB of PGN: 0.5-1.5 CPU-h | 1-2 h, bounded by the network |
| Full | 15-31 GB | 3-6 CPU-h | 4-8 h, bounded by the network; resumable over nights |
| Test month | 1-2 GB | under 1 CPU-h | under 1 h |

The download speed isn't known: the first 1 GB of the pilot measures it.
The table is redone then, before the full run is asked for.

*As built (2026-12-28, code only, nothing downloaded):*
- **engine/src/san.{h,cpp}:** the engine's SAN code (`sanBase`, `toSan`,
  `tidySan`, `fromSan`), moved out of uci.cpp unchanged. The san and
  fromsan commands use it, and their tests pass as before.
- **engine/tools/human_pgn.{h,cpp}** (a library) and
  **human_extract** (the tool):
  - It reads PGN on stdin, so `zstd -dc FILE | human_extract`.
  - Headers are checked first, and a game's moves are read only if it
    passes. The filters:
    - "Rated Blitz…" or "Rated Rapid…";
    - no BOT title;
    - Termination Normal or Time forfeit;
    - a base time over 0;
    - no Variant, SetUp or FEN header;
    - both ratings within ±50 of one band centre;
    - an 8-character Lichess id in Site.
  - Every move needs a [%clk] (else the game is out), and every SAN must
    read as one legal move.
  - Every left-out game is counted by its reason in state.txt.
- **The record is 64 bytes, not the plan's 48.** It adds the game id (for
  the leakage check across months), the time spent on the move (analysis
  only), and flags (rapid; ended on time). Layout: human_pgn.h.
- **Resume:**
  - A checkpoint (default every 2,000 games) flushes the shards and saves
    the input byte offset just past the last complete game, the counts,
    and each band's current shard and its size.
  - A restart skips that many input bytes and cuts each band's open shard
    back to the saved size. A changed setting is refused.
  - A cut input (a partial download) never yields half a game.
  - Exit 0: every quota is filled. Exit 3: the input ended first.
- **Tests:**
  - C++ (unit_tests): clocks, every filter, the records field by field
    (the board as a FEN, the move, both clocks, time spent, castling both
    ways, en passant, a promotion), missing clocks and illegal SAN, and
    the reader on a truncated stream, a saved offset and CRLF.
  - Python (tools/human, in CI): quotas, exit codes, changed settings
    refused, and **a cut input plus a simulated crash mid-shard resumed to
    shards and state byte-identical to one uninterrupted run.**
- **Not built yet:** the download wrapper. It fetches the compressed file
  in byte ranges, keeps it on disk while the extraction runs so a resume
  never downloads twice, and pauses on battery as Phase 4's runner does.
  It comes with the pilot, after the owner's OK.

**Download estimate (before any download; the owner may have a data
limit).** Lichess lists 2026-10 at about 31 GB compressed (95.4M games)
and 2026-11 at 30.9 GB (95.1M); about 325 B per game.

The share of games passing the filters per band isn't known. My estimate
is 1.5-3% at 1300-1700 and 0.5-1.6% at 1100 and 1900 (the rarest). It
assumes a blitz and rapid rating spread of about 1500 ± 350, close
pairing, and about 55% of games rated blitz or rapid with a normal
finish. About 60 positions a game after the 10 skipped plies.

| Step | Games needed | File read (rarest band decides) | Download |
|---|---|---|---|
| Probe (optional, measures the pass rates) | — | 0.2 GB | **0.2 GB** |
| Pilot training: 2M positions × 5 bands, from 2026-10 | about 33k per band | 2-7% | **0.7-2.2 GB** |
| Test set: 10,000 games × 5 bands, from 2026-11 | 10k per band | 0.6-2% | **0.2-0.7 GB** |
| Full training: 12M positions × 5 bands | about 200k per band | 13-42% | **4-13 GB** (the pilot's part counted once) |

- **Pilot plus test: about 1-3 GB in all.**
- **Full: 4-13 GB more.**
- Both are well under the plan's first guess (15-31 GB), which assumed
  lower pass rates.
- The file is in time order, so a partial download takes the **first
  days** of the month. That bias is stated; the test month is sampled the
  same way.

*Probe, measured (2026-12-28):* the first 200,000,000 bytes of 2026-10,
downloaded 12:29-17:21 IST (about **11.4 KB/s** on average, the
network's limit, not the wrapper's), then extracted (exit 3: the input
ended first, as expected).
- **618,081 games read; 323.6 compressed bytes a game** (2,324
  decompressed). The 200 MB is the first 0.65% of the month's games:
  the first hours of 1 October only.
- Left out: not blitz or rapid 235,351; outside every band 282,841;
  bots 2,474; termination 1,230; base 0 47; bad result 2. No game lacked
  clocks, an id or a legal SAN.

| Band | Games kept | Pass rate | Positions | Positions a game |
|---|---|---|---|---|
| 1100 | 10,808 | 1.75% | 538,528 | 49.8 |
| 1300 | 17,092 | 2.77% | 902,563 | 52.8 |
| 1500 | 23,930 | 3.87% | 1,342,890 | 56.1 |
| 1700 | 24,992 | 4.04% | 1,482,962 | 59.3 |
| 1900 | 19,314 | 3.13% | 1,203,821 | 62.3 |

**Corrected estimate** (1100, the rarest band, decides; 2026-11 assumed to
pass like 2026-10; time at the probe's 11.4 KB/s):

| Step | Games read | Download in all | Still to download | Time at 11.4 KB/s |
|---|---|---|---|---|
| Pilot: 2M positions × 5 bands, 2026-10 | 2.30M (2.4% of the file) | 0.74 GB | **0.54 GB** | about 13 h |
| Test: 10,000 games × 5 bands, 2026-11 | 0.57M (0.6%) | **0.19 GB** | 0.19 GB | about 4.5 h |
| Full: 12M positions × 5 bands, 2026-10 | 13.8M (14%) | 4.5 GB | **3.7 GB more** after the pilot | about 90 h |

- **Pilot plus test: 0.93 GB in all, 0.73 GB still to download** (about
  18 h at the measured speed). Inside the earlier 1-3 GB estimate.
- **Full: 3.7 GB more**, inside the earlier 4-13 GB.
- **The time-order bias is stronger than "first days":** the pilot is
  the first ~18 hours of 1 October, the test set the first ~4 hours of
  1 November, the full run about the first 4.5 days. Time of day decides
  which regions are playing, so the pass rates (and the players) of the
  pilot can differ from a whole month's. Recorded as a limitation for
  the technical note.

*Sampling across the month (the owner's decision, 2026-12-28; built, not
run).* The time-of-day bias above is removed by reading frames from the
whole month instead of its first bytes:
- **Why it works:** the monthly file is a run of independent zstd frames
  (about 4.68 MB compressed, exactly 32 MiB of PGN, about 14,400 games
  each), each after a 12-byte skippable frame that holds its size. A frame
  decodes on its own (checked on one from 16 October).
- **The draw** (`fetch.py sample`):
  - The file is cut into `--slices` equal byte slices.
  - In each slice, a start byte is drawn at random from
    `random.Random("SEED:MONTH")`. The first `--frames-per-slice` marked
    frames from there are taken.
  - The same generator shuffles the order the slices are read in. If the
    quotas fill before the last slice, the sample is still spread over the
    month.
  - Every hour of every day gets frames in proportion to its games, as a
    random sample of the month's games would.
- **Cost:** the bytes from the start byte to the first marker (on average
  half a frame) are the tail of an earlier frame and are dropped. So a run
  of k frames costs about k + 0.5 frames: about 50% extra for k = 1, 25%
  for k = 2.
- **Whole games only:** each frame's first and last games are cut off
  (either may be cut by the frame's edges; the last one is dropped even
  when complete). Two games out of about 14,400, unrelated to the moves.
- **Reproducible and resumable:**
  - NAME/sample.json holds the seed, slices, start bytes and order. For
    each slice it lists its frames (offset, size, sha256, first game's UTC
    date and time), and whether the slice is complete.
  - Frames are kept in raw/frames/MONTH/, one file each, written before
    sample.json names them. A rerun downloads only slices not yet
    complete, and a run cut part way goes on from its next frame's known
    offset.
  - One human_extract reads the frames' games in the plan's order and
    resumes by byte offset as before; the frames' sha256 is checked
    before each read.
  - A different seed, month, slice count or run length on the same
    output is refused.
- **IPv4:** every curl call in fetch.py has -4. No system setting changes.
- **Leakage check:** `fetch.py leakage A B` lists the Lichess game ids
  two outputs share. It must be none for the training sample and the test
  sample (exit 1 otherwise). It runs before any training.
- **The 200 MB probe stays a probe:** chess-data/human/probe-2026-10 is
  never a training or test input. A sampled frame can lie in the same
  first 200 MB of the file; it is then downloaded again as part of the
  sample, like any other frame.
- **Sizes** (1100 decides; about 14,400 games a frame):

| Step | Frames needed | Plan (k = 2) | Expected download | Most it can download |
|---|---|---|---|---|
| Pilot, 2026-10 | about 160 | 100 slices | about 0.94 GB | 1.17 GB (all 100) |
| Test, 2026-11 | about 40 | 25 slices | about 0.23 GB | 0.29 GB (all 25) |

  The quotas stop it early, so the expected download is the frames
  needed. With k = 1 (more spread, more waste) the pilot would be about
  1.1 GB. At 0.43-2.0 MB/s over IPv4: pilot 8-37 min, test 2-9 min.

*Done (2026-12-28):*
- **Pilot:** 78 slices, 156 frames, 2M positions per band.
- **Test:** 19 slices, 38 frames, 10,000 games per band.
- **Leakage:** 0 shared ids. No failed frame. About 1.15 GB downloaded.
- **Pass rates, month-wide:** 1.8 / 2.9 / 3.9 / 4.0 / 3.0% (1100-1900),
  close to the probe's.
- **Coverage:** the pilot covers all 31 days and all 24 hours UTC; the
  test set covers 19 days and 14 hours (38 frames).
- **Cleanup:** the frames were deleted after the checks (the owner's
  rule, for the full run too). The samples can be downloaded again from
  sample.json. LOG.md has the tables.

## Weeks 5-9: model and training (RTX 4050, 6 GB)

**Inputs (planes from the side to move's view, the board mirrored for
Black):**
- 12 piece planes, side to move, 4 castling planes, en passant, and a
  repetition plane (from the game's earlier positions in the record
  stream).
- Ratings: the mover's and the opponent's bands as two learned embeddings
  (one model for every band, as in Maia-2's idea).
- **Clock (question c):** the mover's and the opponent's time left,
  log-scaled, and the time control's base and increment, as scalars
  broadcast on planes. The **no-clock** model has these inputs zeroed;
  everything else is identical.

**Output:** 64 × 64 from-to moves plus underpromotions (64 × 3 × 3 for
knight, bishop and rook), about 4,672 logits. Illegal moves are masked
before the softmax (the legal mask built from the engine's move generator
in the extractor, stored per record as a list or rebuilt on the GPU).

**Network:** residual CNN, **6 blocks × 64 filters** first (about 0.45M
weights in the blocks). 12 × 128 only if 6 × 64 trains in under 2 h an
epoch and its validation accuracy is still rising at the end. Cross-entropy
on the played move, bf16 mixed precision, Adam, checkpoints every epoch.
The same GPU temperature guard (stop at 87 °C) and plugged-in rule as
Phase 4.

**Experiment matrix (question c):**
1. no clock, 30 s filter on (the Maia setting: the baseline);
2. no clock, filter off;
3. clock inputs, filter off.

The answer is 3 vs 2 on the same test positions, by band and by time
left, with a paired bootstrap over test games. 1 vs 2 shows what the
filter itself does.

**Tracking:** top-1 and top-3 accuracy per band every epoch, on a
validation split by game.

**GPU time (estimate):**
- 6 × 64 on about 55M positions at maybe 15-30k positions/s: 30-60 min an
  epoch, 5-10 epochs, **3-8 h a run**. Three runs: two or three nights.
- Pilot-data runs first (about 10 min each) to check the pipeline.
- Overnight runs only after the owner's OK.

**Memory:** 55M records × 48 B = 2.6 GB in RAM, and fits on the GPU in
part. Planes are built on the GPU from the records, as in Phase 4.

*As built for run 1 (2026-12-28, written before training; the owner's
rules):*
- **Pipeline:**
  - `human_prep` (C++, the engine's move generator) turns each 64-byte
    record into a 96-byte record from the side to move's view, plus its
    legal moves.
  - All 10,000,111 pilot records were prepared; every played move is legal
    there.
  - `tools/human/policy.py` builds the planes and the legal mask on the GPU;
    `train_policy.py` trains.
- **Inputs, 25 planes:**
  - 12 piece planes and Black to move;
  - 4 castling planes, en passant, repetition;
  - **both ratings as `(r − 1500) / 400` scalar planes**: the exact rating
    encoding decided above, which replaces this section's earlier "two
    learned embeddings";
  - 4 clock planes, zero in runs 1 and 2.
  - The repetition plane only sees the game's kept positions (plies 11 on).
- **Output: 4,168 classes, not about 4,672.** From-to (4,096, queen
  promotions included) plus 72 underpromotions (file, direction, N/B/R).
  Illegal moves are masked before the softmax.
- **Network:** a 3×3 stem, 6 residual blocks × 64, then a 1×1 conv to 32
  planes and a linear layer to 4,168. The linear head is most of the
  weights.
- **Training:**
  - Adam, lr 1e-3, batch 1,024, bf16 autocast, seed 1, at most 12 epochs.
  - The learning rate is cut by 0.3 after any epoch without a new best
    validation loss; training stops after 2 such epochs.
- **Validation (the owner's rule):** 5% of the pilot's GAMES. A game is in
  validation when the first 8 bytes of BLAKE2b(its 8-byte Lichess id) are
  0 mod 20. The 2026-11 test set is not read until the final evaluation.
- **Epoch selection:** lowest validation loss on ALL validation positions
  (the same positions for every run, the 30 s filter applies to training
  only). Reported every epoch:
  - train and validation loss;
  - validation top-1/3/5 overall and per band, and top-1 on the
    validation positions with ≥ 30 s left;
  - the GPU's highest temperature and the time.
- **Stops:**
  - the GPU at 87 °C (Phase 4's guard);
  - **any validation top-1 (overall or one band) above 65%: stop, exit 2,
    check for leakage**. The tests show this alarm firing on synthetic
    games that all repeat one line.
  - Training pauses on battery.
- **Run 1 is a pipeline pilot:** 10M positions, not the full data. Its
  numbers check the pipeline. They are not the study's results.

*Pilot follow-ups (the owner's order, 2026-12-28; all pilot work):*
- **Cross-band check on validation data** (`tools/human/crossband.py`):
  - The model is given band X: both rating planes set to X's centre.
  - It is scored on band Y's validation positions, top-1, for all 5×5
    pairs.
  - Controls: the true ratings; the rating planes zeroed (which means 1500
    in this encoding); and each position given the ratings of a random
    validation position from any band.
- **Convolutional policy head (Leela's layout):**
  - Two layers: a 3×3 conv (64 filters), then a 1×1 conv to 73 move planes
    per from-square. The 73 planes are 56 queen-line moves (8 directions ×
    distance 1-7), 8 knight moves and 9 underpromotions.
  - The output is gathered into the 4,168 classes; the 2,304 from-to pairs
    no piece can make get a constant 0 and are always masked.
  - Weights: 500,169, against 9,000,776 for the linear head (head 41,737
    against 8,542,344; stem and blocks 458,432 in both).
  - The rerun ("run 1b") keeps run 1's settings: no clock, the 30 s filter,
    the same data, split, seed, optimiser and stopping rule. Compared on
    validation top-1/3/5 and on the train-validation gap.
- The stay-awake request: train_policy.py asks Windows not to sleep while
  it runs (SetThreadExecutionState). No system setting changes.

*Rating-signal checks (the owner's order, 2026-12-29; pilot work, before
any full training run):*
- **(b) Diagnostic** (`tools/human/rating_diag.py`, validation data, run
  1b's kept epoch). The model is run with both rating planes at band A and
  at band B, for 1100 vs 1900 and for 1500 vs 1700. Reported:
  - the share of positions whose top move changes;
  - KL in both directions and total variation over legal moves;
  - the probability of the played move under each.
- **(a) FiLM ablation, "run 1c":** run 1b exactly (conv head, no clock,
  the 30 s filter, the same data, split, seed and 12-epoch cap), plus FiLM.
  - A 2→32→768 network of the two rating inputs gives each block's output
    a per-filter scale (1 + γ) and shift β.
  - It is zero-initialised, so it starts as run 1b's net. +25,440 weights
    (525,609 in all).
  - The rating planes stay as inputs too, and FiLM reads them back from the
    input, so the cross-band check changes both.
  - Judged against run 1b on validation top-1/3/5 and loss, the cross-band
    table (diagonal peaks, spread), the shuffled-rating cost and the (b)
    diagnostic.
  - **Rule, written before the run:** FiLM goes into the full runs if it
    raises validation top-1 by at least 0.2 points, or raises the
    shuffled-rating cost by at least 0.3 points without lowering top-1.
    Otherwise the plainer run 1b net is used.
  - *Result (2026-12-29): top-1 +0.23 points (48.82% against 48.59%),
    shuffled-rating cost not raised (0.41 against 0.47). By the rule,
    FiLM is in for the full runs, pending the owner's OK. LOG.md has the
    table and the caveats.*

*Full-run training from chunks (built 2026-12-29, the owner's order):*
- 60M positions with their legal moves (about 10 GB) fit neither the
  GPU's 6 GB nor this laptop's 16 GB of RAM.
- `tools/human/chunks.py build` reads human_prep's output through memory
  maps and writes:
  - the validation set (the same rule: 5% of games by BLAKE2b of the id);
  - the training positions under one seeded permutation, cut into chunks
    of 10M.
- `train_policy.py --chunks NAME` holds the validation set and one chunk
  on the GPU. It takes the chunks in a fresh seeded order each epoch,
  shuffles inside each chunk, and applies the 30 s filter at load. So an
  epoch sees every training position once, as with `--data`.
- **Epoch cap 40** (was 12 for the pilots) so the stopping rule (2 epochs
  without a new best validation loss) ends the full runs.
- Tests:
  - the chunks hold exactly the training positions, and val exactly the
    validation positions;
  - every record keeps its own legal moves;
  - the same seed gives the same chunks;
  - an epoch from chunks trains on exactly the filtered training
    positions.

*Pause, resume and full run 1's deviation (2026-12-29, the owner's
decisions):*
- **Full checkpoints:** train_policy.py writes `state.pt` after every
  chunk (about 5 min of a full run) and every epoch. It holds the
  weights, Adam's state with the learning rate, the epoch and the chunks
  done in it (with their running loss), the best so far, the
  stopping-rule counter, the data-order generator and the RNG.
  - `--resume` continues from the next chunk with the same chunk order,
    optimizer, learning rate and stopping-rule state.
  - `tools/human/train_ctl.py` has status, pause (after the epoch), stop
    (at the chunk's end, or within 200 steps) and resume.
  - A temperature-guard stop is resumed from the last checkpoint and
    logged.
  - Tested exact on the CPU against an uninterrupted run.
- **Full run 1 deviates:** it started before full checkpoints existed.
  The 87 °C guard stopped it 8 minutes into epoch 8.
  - It continues from epoch 7's weights. The learning rate, the best
    epoch, the stopping-rule counter, the data-order generator and the
    RNG are rebuilt exactly (`state_from_weights.py`, tested against a
    real checkpoint).
  - **Adam's moment estimates start fresh** at epoch 8: they were never
    saved.
- **Rule, agreed before any test result:** if full run 1's final test
  top-1 differs from run 2's or run 3's by less than 0.3 points, or their
  intervals overlap heavily, run 1 is rerun cleanly from scratch before
  that comparison is reported.
- No CPU-heavy work while a GPU run is on: the laptop's CPU and GPU share
  their cooling.

*The minimum-improvement rule (2026-12-31, the owner's decision; a
deviation added during full run 1, before the sealed test set was
opened):*
- **Why:** training time and GPU heat on the laptop. Each epoch takes
  about 33 min, and the 87 °C guard stopped run 1 three times.
- **The rule:** stop after **2 epochs in a row that each improve the
  validation loss by less than 0.002**. Improvement means the previous
  epoch's val loss minus this epoch's, so an epoch with no new best
  counts as under 0.002.
  - **It counts only epochs trained after the second learning-rate
    cut.** Before that, training follows the original schedule.
  - The learning rate is cut ×0.3 on an epoch with no new best (a
    plateau rule, not fixed epochs). The old stopping rule (2 epochs in
    a row without a new best) and the 40-epoch cap stay.
  - Whichever of the three comes first ends the run.
- **Final model of each run:** the checkpoint with the lowest validation
  loss up to the point the run ends (best.pt).
- **How it was decided:**
  - First proposed: count the rule from epoch 1. Checked on run 1's
    logged epochs, it would have stopped run 1 after **epoch 14** (val
    loss 1.5367). Epochs 13 and 14 improved by only 0.00037 and 0.00132.
  - But most of the late gain comes after the learning-rate cuts. Epoch
    19, the first after the first cut, improved by 0.0112, and by epoch
    23 the val loss was 1.5184, about 0.018 below epoch 14. So it was
    changed to count only after the second cut.
  - This was decided from validation loss only, before the test set was
    opened.
- **Run 1's cuts:** after epoch 18 (lr 0.0003 from epoch 19) and after
  epoch 22 (lr 0.00009 from epoch 23). The rule counts from epoch 23.
  Epoch 23 improved by 0.0030, so the rule hadn't triggered when it was
  added; run 1 continues until a rule or the cap ends it.
- **The same for all three runs:**
  - Runs 2 and 3 use it from epoch 1, with the same seed, data, batch
    size, learning-rate schedule and everything else as before.
  - `train_policy.py --min-delta 0.002` (counted after
    `--min-delta-after-cuts 2`, the default).
  - Run 1 got it on resume (`settings.json` records `added_on_resume`).
    On a resume the rule is also checked against the logged epochs.
- The 0.3-point rerun rule above still stands.

*Cross-band table: per-band models replaced by one conditioned model
(2026-12-31, planned, not run):*
- The original "done when" asked for per-band models, each best on its
  own band. Instead, one model is told the players' ratings (FiLM on the
  rating planes) and trained on all five bands together.
- **Why:**
  - One model sees 5× the data a per-band model would.
  - It costs one training run per question instead of five, which on
    one laptop GPU is the difference between nights and weeks.
  - It's the approach of Maia-2 (one rating-aware model).
- **The table:** tell the model rating X (1100, 1300, 1500, 1700 or
  1900, both players' rating planes set to X) and score it on test
  positions from band Y, for every X × Y pair: a 5 × 5 grid of top-1,
  with 95% intervals, for each of the three runs.
- **Expected:** accuracy in each column (band Y) peaks where X = Y, or
  at a neighbour. If it doesn't, that's reported as it is.
- **Test set:** the sealed test2-2026-11 set is opened once, only after
  all three runs finish, for the full evaluation including this table.

## Weeks 10-11: evaluation (the report's core)

On the 2026-11 test set (10,000 games per band, about 300-400k positions;
subsets where the CPU cost needs it):

1. **Against Ply at depths 1-10:** top-1 agreement of Ply's best move with
   the human move, per band. Is depth-weakening a good human imitation?
   - CPU: depth 10 costs about 10-50 ms a position. On 20,000 positions
     per band (100k), depths 1-10, that's **about 3-6 CPU-h** at Idle, 2
     threads. The owner's OK first.
2. **Cross-band table:** the conditioned model told "band X", tested on
   band Y. It's a 5 × 5 grid, GPU minutes. This replaces per-band
   models; the plan is under "Cross-band table" above.
3. **Calibration:** predicted probability against actual frequency, in
   reliability bins, with the expected calibration error, per band.
4. **Blunder prediction AUC (the second analysis):**
   - Labels: a move is a blunder if Ply's evaluation (fixed nodes, e.g.
     200k a position, NNUE) drops the mover's win probability by ≥ 0.10,
     Maia's threshold.
   - The score is 1 − the model's probability of the played move, or a
     small separate head. AUC with and without the clock inputs.
   - CPU: 2 positions a move × 100k = **about 4-8 CPU-h**. The owner's OK
     first.
5. **Charts:** matplotlib, one per item above, saved as PNG with the data
   as CSV next to each, in chess-data (the technical note's figures).

## Weeks 12-13: into the app

**Rule: the AI logic lives in the C++ engine.** Two options, measured
before choosing:

| | (a) policy net in the engine | (b) ONNX Runtime (Web/Mobile) |
|---|---|---|
| Code | a small CNN inference in C++: int8 or int16 weights, SIMD paths = scalar exactly, C++ = PyTorch within a stated tolerance (as the NNUE) | the PyTorch model exported to ONNX; JS/Kotlin call it beside the engine |
| Size | 6 × 64 at int8: about 0.5 MB of weights, in ply.wasm and libply.so | the model (about 1-2 MB at fp16) + ONNX Runtime's wasm (several MB; measured) |
| Speed | about 30M multiply-adds a move: an estimated 5-30 ms in WASM SIMD, faster natively | similar or faster with its kernels; startup heavier |
| Offline | yes (in ply.wasm and the APK) | yes, if the runtime is cached by the service worker |
| The rule | kept | broken: the AI would live outside the engine |

**Recommendation: (a).** It keeps the rule, the same four-path testing
as the NNUE and one download. (b) is measured only as a comparison
(size, speed on the owner's phone), not shipped.

**Playing mode:**
- A new UCI option (e.g. `setoption name Human value 1300`) makes "go"
  sample a move from the model's probabilities at temperature 1.0, over
  legal moves only. A seed option makes tests reproducible.
- With the clock model, the engine passes the game's real clocks.
- The UI: the existing Coming soon card becomes "Play a human-like bot",
  with a band selector (1100-1900).
- **Size impact:** ply.wasm about +0.5-0.7 MB (about +0.3-0.5 MB gzip);
  the APK about +0.5 MB. The budgets are the owner's decision before the
  website takes it (as with king buckets).

## Weeks 14-15: technical note

Four to six pages for a professor:
- the question, the data and its filters, the model, the three-run
  matrix;
- the evaluations with confidence intervals, the limitations;
- citations to Maia, Maia-2 (and Maia-3 once read).

Drafted in docs/ (Markdown, figures from the CSVs). The owner arranges the
review.

**Limitations the note must state:**
- **First days of the month:** the Lichess files are in time order, and
  a partial download stops when the quotas fill. So the training data
  comes from the first days of 2026-10 and the test data from the first
  days of 2026-11, not from whole months.
- Players appear in both months.
- Ratings are Lichess Glicko-2, in 100-point bands.
- Blitz and rapid only.
- Blunder labels come from Ply's evaluation, not Stockfish's.

## Predictions (before any data)

| What | Prediction |
|---|---|
| Games passing the filters | 0.5-1.5% of a month per band; the 1100 and 1900 bands the rarest |
| Pilot download | under 5 GB; wall time bounded by the network |
| 6 × 64, top-1, the no-clock baseline | 47-53% averaged over bands (Maia's range, with less data) |
| Clock inputs (run 3 vs 2) | **+0.5 to +2 points** top-1 overall; **+3 to +8** on moves with under 30 s left; nothing measurable above 2 minutes |
| The 30 s filter | dropping low-time positions *raises* the baseline's reported accuracy by 0.5-1.5 points (they are harder), so it flatters the no-clock model |
| Ply at depths 1-10 | 35-45% top-1 at its best depth, below the model in every band; its agreement grows with depth in the higher bands |
| Cross-band | each band's accuracy peaks when told its own band or a neighbour |
| Calibration | ECE under 0.03 in every band |
| Blunder AUC | 0.70-0.78; with clock inputs +0.02 to +0.06 |
| In-engine inference | 5-30 ms a move in WASM SIMD; ply.wasm +0.3-0.5 MB gzip |

## Phase 5 is done when

- the model beats the depth-limited Ply baselines in every band (top-1,
  95% interval above);
- the cross-band table is made;
- the calibration and blunder plots are made;
- "Play a human-like bot" works on the website;
- the technical note is drafted and reviewed.

## The owner's OK is needed before

1. the pilot download and extraction;
2. the full data run;
3. each training run;
4. the engine runs over the test set (depths 1-10 and the blunder labels);
5. any match;
6. the website and APK budgets.
