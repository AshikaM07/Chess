# Design Decisions

Why things are built the way they are, not what they do — the code and
`docs/LOG.md` cover the what. One entry per decision that wasn't obvious.

## Mailbox board before bitboards

Started with a flat 64-entry array indexed by square instead of bitboards.
It's slower but every operation — "what's on e4", "print the board" — is a
direct array read, so a movegen bug is easy to see by eye. Bitboards come
once perft is proven correct on the simple version, so any new bug after
that point is localized to the bitboard/magic-number code, not tangled up
with a still-unproven move generator.

## `char squares_[64]` and `Square = int`, not enums

The roadmap's plan called for `enum Piece board[64]`, `enum Color`, and an
`enum Square`. What's here instead is `char squares_[64]` holding FEN piece
letters directly (`'P'`/`'p'`, `'.'` for empty) and `using Square = int`.

This maps straight onto FEN — `setFromFEN`/`toFEN` don't need a
letter-to-enum translation table in either direction — and it's already
verified correct by perft to depth 6. `Color` is a real enum today because
nothing needed it not to be; `Piece`/`Square` stayed loose because nothing
has needed them typed yet.

That changes at bitboards: a bitboard array is indexed as `bitboards[piece]`
(12 of them, one per piece/color combination), so `Piece` and `Color` need
to be real small integer types then, not just for style. `Square` can stay
`int` even after that — it only earns its own enum once square/int mix-ups
are worth the compiler catching, which isn't yet. The two representations
will run side by side during the bitboard rewrite so perft can diff them
against each other, the same way the incremental Zobrist hash is checked
against a from-scratch recompute.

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
