# Experiment Log

## 2026-09-28 — Phase 1: mailbox board + move generation

**What I built:** 8x8 mailbox board representation, FEN parsing, full legal
move generation (castling incl. rights loss, en passant, all promotions,
pins/checks/double checks via make-move-then-check-own-king), make/unmake
with an undo stack, and a perft test harness against the 6 standard
Chess Programming Wiki test positions.

**Result:** All 6 positions match exactly at the Phase 1 acceptance depths
(depth 6 start position = 119,060,324 nodes; depth 5 on Kiwipete, Position 3
[depth 6], 4, 5, 6 = up to 193,690,690 nodes). ~2.4M nodes/sec average,
up to ~12M nps on shallow depths. 610M total nodes verified, zero mismatches.

**What I learned:**
- Legality is checked by making the move on the real board, checking if the
  side that just moved is in check, then unmaking — no board copying needed.
  Copying the board (including move history) on every node was the first
  approach and would have been a needless allocation on every single node.
- MinGW-w64/ld on this machine breaks when the *toolchain's own install
  path* contains a space (e.g. `C:\Users\Ashika Maje\...`) — `default-manifest.o`
  resolution fails with a bizarre "cannot find C:/Users/Ashika" error, because
  something in collect2/ld's internal command line isn't quoting that internal
  path. This is unrelated to spaces in the *project* path, which worked fine.
  Fix: install the toolchain itself somewhere with no spaces (used MSYS2 at
  `C:\msys64`, GCC 16.2 via `ucrt64`) rather than the WinLibs winget package,
  which lands under `%LOCALAPPDATA%` (spaced, since the Windows username has
  a space in it).
- Also had to statically link the runtime (`-static -static-libgcc
  -static-libstdc++`) since the built .exe otherwise fails at runtime with
  `STATUS_DLL_NOT_FOUND` unless the MSYS2 `ucrt64/bin` directory happens to
  be on PATH.

**Next steps (rest of Phase 1):**
- Bitboard representation + magic bitboards for sliding pieces, benchmarked
  against the mailbox version's nps.
- Zobrist hashing (incrementally updated on make/unmake) for repetition
  detection and the transposition table later.
- Unit tests for individual special-move rules (not just perft counts) so a
  failure points at the specific rule, not just "some node somewhere is wrong."
