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

Status: **in progress**. See `docs/LOG.md` for details.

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
- Still to do: bitboards + magic bitboards for sliding pieces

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

This runs the GoogleTest unit tests and a quick perft sanity check (depth
cap 4) — what CI runs on every push. For the full Phase 1 acceptance depths
(depth 6 start position, depth 5 on the rest — slow, ~1 min, run locally
before a commit rather than on every push):

```
ctest --output-on-failure -L slow
```

`perft_divide` is useful for bisecting a movegen bug against a known-good
engine (e.g. Stockfish's `go perft <depth>`):

```
./engine/perft_divide.exe <depth> ["<fen>"]
```

## CI

`.github/workflows/ci.yml` builds Debug and Release on `ubuntu-latest` and
runs `ctest` on every push and pull request.
