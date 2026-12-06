# PGN test corpus

The games that `web/test/pgn.corpus.test.ts` reads with Ply's own PGN
reader and checks with the engine (DESIGN.md, "Move list, PGN and saved
games"). Each game is checked move for move against chess.js and written
and read back. The files are samples, kept small (about 2.2 MB together);
the scripts that made them are in `tools/pgn-corpus/`, and the full
sources stay outside the repository.

| File | Games | Source | Licence | How it was chosen |
|---|---|---|---|---|
| `lichess-2013-01-sample.pgn` | 2,000 | The Lichess open database, standard rated games of **January 2013** (`lichess_db_standard_rated_2013-01.pgn.zst`, 121,332 games), https://database.lichess.org/ | **CC0** (public domain dedication) | A uniform random sample of the whole month: reservoir sampling with seed 20261206. Command: `node tools/pgn-corpus/sample-lichess.mjs 2013-01 2000 20261206`. The download is kept in `chess-data/lichess/`. |
| `own-games-sample.pgn` | 200 | Ply's own engine games: the fastchess SPRT and gauntlet PGNs under `chess-data/` (69,726 games in 54 files) | Ply's own games (see `LICENSE`) | A uniform random sample over every game in those files: reservoir sampling with seed 20261206. Command: `node tools/pgn-corpus/sample-local.mjs 200 20261206`. These games start from opening-book FENs and carry engine comments such as `{+0.35/12 0.21s}`. |
| `tricky.pgn` | 5 | Written by hand for these tests | Ply's own (see `LICENSE`) | Edge cases that must all be read: nested variations, comments containing brackets and parentheses, NAGs, escaped quotes and backslashes in tags, `%` and `;` lines, `0-0`, promotions without `=`, glued move numbers, a FEN start with Black to move, a game with no result token and CRLF line endings. |

The `.pgn` files are stored byte for byte (`-text` in `.gitattributes`), so
CRLF lines and the like reach the tests exactly as written.
