# Chess

A chess engine built from scratch that (eventually) plays like a human at a
chosen rating and explains its moves in plain language, rather than chasing
raw engine strength.

## Layout

- `engine/` — C++ engine core (board, move generation, search)
- `ml/` — Python + PyTorch training on real games, rated by player Elo
- `web/` — Next.js + TypeScript frontend, engine compiled to WebAssembly
- `backend/` — accounts, games, analysis storage
- `docs/experiment_log.md` — running log of what changed and what it did to Elo

## Phase 1: board and move generation

Status: **done**. See `docs/experiment_log.md` for the 2026-09-28 entry.

- 8x8 mailbox board, FEN in/out
- Full legal move generation: castling (+ rights loss), en passant,
  promotion to any piece, pins, checks, double checks
- Make/unmake via an undo stack
- Perft-tested against the 6 standard Chess Programming Wiki positions,
  exact match at depth 6 (start position) / depth 5 (others)

## Building

Requires a C++17 compiler and CMake. On Windows, avoid installing the
toolchain itself into a path containing spaces (see the experiment log for
why) — this repo was built against MSYS2's UCRT64 GCC at `C:\msys64`.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## Running the tests

```
./build/engine/perft_test.exe            # quick sanity check, depth cap 4
./build/engine/perft_test.exe --full     # Phase 1 acceptance depths (slow, ~4 min)
```

`perft_divide` is useful for bisecting a movegen bug against a known-good
engine (e.g. Stockfish's `go perft <depth>`):

```
./build/engine/perft_divide.exe <depth> ["<fen>"]
```
