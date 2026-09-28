# Chess

A chess engine built from scratch in C++ that plays like a human at a chosen
rating and explains players' mistakes in plain language. Every improvement is
measured in Elo through statistical testing, and the engine runs in the
browser.

## Layout

- `engine/` — C++20 engine core (board, move generation, search)
- `training/` — Python + PyTorch training on real games, rated by player Elo
- `web/` — Next.js + TypeScript frontend, engine compiled to WebAssembly
- `backend/` — FastAPI + PostgreSQL: accounts, games, analysis storage
- `tools/` — scripts: bench, SPRT runners, data download
- `docs/LOG.md` — running experiment log: what changed and what it did to Elo
- `docs/DESIGN.md` — why each non-obvious design decision was made

## Phase 1: board and move generation

Status: **code complete**, per the original checklist. See `docs/LOG.md`
for details.

- 8x8 mailbox board, FEN in/out
- Full legal move generation: castling (+ rights loss), en passant,
  promotion to any piece, pins, checks, double checks
- Make/unmake via an undo stack
- Incremental Zobrist hashing, checked against a from-scratch recompute at
  every perft node
- Perft-tested against the 6 standard Chess Programming Wiki positions,
  exact match at depth 6 (start position) / depth 5 (others)
- 16-bit packed `Move`, precomputed knight/king attack tables
- Rule-specific regression tests (castling rights lost by capture, en
  passant pin, castling through/into check) alongside perft
- Bitboard board (`BitBoard`) alongside the mailbox one, verified against
  the same perft counts
- Magic bitboards for sliders (`Magic::rookAttacks`/`bishopAttacks`),
  O(1) lookup replacing the ray walk; see `docs/LOG.md`'s Week 7 entry
- Zobrist hashing on both boards now (`BitBoard`'s piece keys fold into
  `addPiece`/`removePiece`/`movePiece`, verified at perft depth 4)
- `BitBoard` generates legal moves via pin/check bitmasks instead of
  make/unmake+`inCheck` per candidate — see `docs/DESIGN.md`'s "Pin and
  check masks" entry; **~12.4x the mailbox version's nps** (well past
  Phase 1's "at least 5x" target), measured in isolation — see
  `docs/LOG.md`'s Week 8 entry
- Differential test: the new pin/check-mask move lists vs. the old
  make/unmake ones, sorted and compared at every node to depth 4, all 6
  positions — perft's node counts alone can't catch two movegen bugs that
  cancel out; this can
- Everything above is Phase 1's original checklist except being able to
  explain magic bitboards and pin masks on a whiteboard — that one's not
  code

## Phase 2: the classical engine

Status: **in progress**. See `docs/LOG.md` for details.

- `uci_engine` — a working UCI engine: `uci`/`isready`/`ucinewgame`/
  `position`/`go`/`stop`/`quit`, threaded so `stop` is instant regardless
  of how deep the search currently is; `bench`/`d` are non-standard but
  near-universal engine extensions (fixed-position speed benchmark, board
  debug print)
- Material-only eval, iterative deepening, checkmate/stalemate scoring
  (`score mate N` on the wire, not a raw `cp` number)
- Alpha-beta pruning (`Search::alphaBeta`), checked move-for-move and
  score-for-score against the untouched reference negamax
  (`Search::negamaxReference`) at every depth 1-4 across 50 positions —
  see `docs/DESIGN.md`'s "`negamaxReference` stays" entry
- **Bench baseline (alpha-beta): 25,193,792 nodes, 3.9M nps at depth 5**
  (50 fixed positions — see `docs/LOG.md`'s Week 3 entry; the old
  unpruned-negamax depth-4 baseline, 82,139,873 nodes, stays in the log as
  a different algorithm's number, not overwritten)
- `tools/sprt.sh` + fastchess + a 30-line opening book
  (`tools/openings.epd`, generated from real theory — see
  `docs/LOG.md`'s Weeks 3-4 follow-up entry): SPRT-validated at the
  spec'd `10+0.1`, full concurrency, that alpha-beta beats plain negamax
  (246 wins / 14 losses / 120 draws over 380 games, nElo +389 ± 35) —
  confirms the testing pipeline works before trusting it on a real, small
  Elo change
- Known missing: threefold repetition and the 50-move rule aren't
  implemented yet
- Still to do: quiescence search, better move ordering, and everything
  else in Phase 2's 17 weeks

## Building

Requires a C++20 compiler and CMake 3.15+. On Windows, avoid installing the
toolchain itself into a path containing spaces (see `docs/LOG.md` for why)
— this repo is built against MSYS2's UCRT64 GCC at `C:\msys64`.

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Build types: `Debug` (`-g -O0`, plus `-fsanitize=address,undefined` where the
toolchain supports it — see `docs/DESIGN.md`) and `Release` (`-O3
-march=native`). Both compile under `-Wall -Wextra -Wpedantic -Werror`.

## Running the tests

```
cd build
ctest --output-on-failure -LE slow
```

This runs all unit tests plus `PerftFast`/`BitBoardPerftFast` (depth 1 and
3 on all 6 standard positions, each depth/position/board its own named
test) — what CI runs on every push. `PerftSlow`/`BitBoardPerftSlow` have
the Phase 1 acceptance depths (depth 6 start position, depth 5 on the
rest, ~1 min) as their own binary so they can be labeled and skipped
above; run them locally before a commit:

```
ctest --output-on-failure -L slow
```

**Run the slow tier locally before merging any change to move generation**
— it's the only thing that runs `BitBoardDifferential` (the pin/check-mask
generator diffed move-for-move against the old make/unmake one), and CI
never runs it (too slow for every push).

`perft_test.exe` isn't a test (nothing above registers it with ctest) —
it's a benchmark/bisection tool: it prints nodes-per-second per depth
(the mailbox-vs-bitboard comparison numbers in `docs/LOG.md` come from it)
and its `--full` flag reruns everything `PerftSlow` checks, for exploring
by hand. `perft_divide` is the other bisection tool, useful for diffing
against a known-good engine (e.g. Stockfish's `go perft <depth>`) to
localize a movegen bug to one root move:

```
./engine/perft_test.exe --full
./engine/perft_divide.exe <depth> ["<fen>"]
```

`magic_finder.exe` is the offline tool that found the rook/bishop magic
numbers in `engine/src/magic_numbers.h` (see `docs/DESIGN.md`); it's not
run as part of a normal build and only needs rerunning if the attack-set
definition it searches against ever changes:

```
./engine/magic_finder.exe > engine/src/magic_numbers.h
```

## Playing the engine

`uci_engine.exe` speaks UCI over stdin/stdout — point a GUI (e.g. Cute
Chess) at it, or talk to it directly:

```
./engine/uci_engine.exe
uci
isready
position startpos
go depth 4
```

`bench [depth]` (default depth 5) runs the fixed 50-position speed
benchmark and prints total nodes/time/nps; `d` prints the current board
and FEN.

## Measuring an Elo change

`tools/sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]` runs
an SPRT between two UCI engine binaries via [fastchess](https://github.com/Disservin/fastchess)
(`winget install Disservin.FastChess`, or your platform's equivalent),
using `tools/openings.epd` (30 standard opening lines — regenerate with
`opening_book_generator.exe > tools/openings.epd` if it ever needs
extending) unless a different book is passed. Build the "before" binary
from whatever commit you're comparing against (a throwaway
`git worktree add ../base-worktree <commit>` + build works well) and pass
its path as `base_engine`.

## CI

`.github/workflows/ci.yml` builds Debug and Release on `ubuntu-latest` and
runs `ctest` on every push and pull request.
