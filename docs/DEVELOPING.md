# Developing Ply

Notes for working on Ply: the engine (toolchain, build flags, tests, bisection tools, strength testing), the website, the Android app, CI, and publishing a release.

## Toolchain

- A C++20 compiler and CMake 3.15+.
- **Windows:** the repo is built with MSYS2's UCRT64 GCC at `C:\msys64`. Don't install the toolchain into a path containing spaces ([LOG.md](LOG.md) explains why). MinGW binaries are statically linked, so they run without the toolchain's DLLs on `PATH`.
- **Linux:** any recent GCC or Clang. CI uses `ubuntu-latest`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

(On Windows the executables end in `.exe`.)

## Build types and flags

| Build | Flags |
|---|---|
| Both | `-Wall -Wextra -Wpedantic -Werror` |
| `Debug` | `-g -O0`, plus `-fsanitize=address,undefined` where the toolchain has the sanitizers (on by default, off on MinGW; override with `-DENABLE_SANITIZERS=ON/OFF`) |
| `Release` | `-O3 -march=native` (no `-march=native` for WebAssembly or Android) |

CI builds and tests both `Debug` and `Release` on every push.

## Test tiers

```sh
cd build
ctest --output-on-failure -LE slow   # what CI runs on every push
ctest --output-on-failure -L slow    # the slow tier, about a minute: local only
```

- **Fast tier** (`unit_tests`): every unit test, plus `PerftFast` and `BitBoardPerftFast` (depths 1 and 3 on the 6 standard positions, each depth, position and board its own named test).
- **Slow tier** (`perft_slow_tests`, labelled `slow`): `PerftSlow` and `BitBoardPerftSlow` at the acceptance depths (6 from the start position, 5 on the rest), `BitBoardDifferential`, the search differential tests and the game-position tests.

> **Run the slow tier locally before merging any change to move generation.** It is the only thing that runs `BitBoardDifferential`, which diffs the pin/check-mask generator move-for-move against the make/unmake one to depth 4. Perft's node counts alone can't catch two movegen bugs that cancel out; this can. CI never runs it (too slow for every push).

## Perft and bisection tools

`perft_test` isn't a test (it isn't registered with ctest). It's a benchmark and bisection tool: it prints nodes per second per depth (the mailbox-vs-bitboard numbers in [LOG.md](LOG.md) come from it), and `--full` reruns everything `PerftSlow` checks, for exploring by hand.

`perft_divide` localizes a movegen bug to one root move, by diffing its per-move counts against a known-good engine (for example Stockfish's `go perft <depth>`):

```sh
./build/engine/perft_test --full
./build/engine/perft_divide <depth> ["<fen>"]
```

## magic_finder

`magic_finder` is the offline tool that found the rook and bishop magic numbers in `engine/src/magic_numbers.h` ([DESIGN.md](DESIGN.md) explains the method). It isn't part of a normal build's work; rerun it only if the attack-set definition it searches against changes:

```sh
./build/engine/magic_finder > engine/src/magic_numbers.h
```

## Talking to the engine

`uci_engine` speaks UCI over stdin/stdout: point a GUI (for example Cute Chess) at it, or type to it:

```text
uci
isready
position startpos moves e2e4
go depth 10
```

Beyond standard UCI:

| Command | What it does |
|---|---|
| `bench [depth]` | The fixed 50-position speed benchmark (default depth 5): total nodes, time and nps. **The node count is 289924** on every target (native, WebAssembly, Android); a change that alters it changes the search. `bench 5 -lmr` (or `-pvs`, `-null`, `-rfp`, `-futility`, `-aspiration`, `-repetition`) switches one search feature off to measure it in the same binary. |
| `d` | Prints the current board and FEN. |
| `legalmoves`, `san`, `fromsan` | Used by the website and the app: the position's status and legal moves, moves to SAN, and SAN back to moves. |

The engine implements threefold repetition and the fifty-move rule (in search and as game results), and `stop` is instant at any depth (the search runs on its own thread).

## Measuring a change: SPRT

Every engine change is kept or rejected by an SPRT:

```sh
tools/sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]
```

- **fastchess** runs the games: `winget install Disservin.FastChess`, or your platform's equivalent.
- **Defaults:** bounds `[0, 5]` nElo ("is this clearly better?"; `[-3, 1]` asks "is it at least not harmful?", see [DESIGN.md](DESIGN.md), "Choosing SPRT bounds"), time control `10+0.1`, and the 500-position `tools/openings_balanced.epd` book. The older 30-line `tools/openings.epd` made games correlated; [LOG.md](LOG.md) has the numbers.
- **Concurrency** defaults to 8 (`SPRT_CONCURRENCY`). The script keeps a Windows machine awake during the run and reports any time losses loudly: a stall shows up as games lost on time, and those corrupt the result.
- **The base engine:** build it from the commit you're comparing against. A throwaway worktree works well:

```sh
git worktree add ../base-worktree <commit>
cmake -S ../base-worktree -B ../base-worktree/build -DCMAKE_BUILD_TYPE=Release
cmake --build ../base-worktree/build --parallel
tools/sprt.sh build/engine/uci_engine ../base-worktree/build/engine/uci_engine
```

Log the result in [LOG.md](LOG.md), accepted or not, with the bench node count.

## The website

The website is in `web/` (Next.js, static export). It needs `ply.js` and `ply.wasm` in `web/public/engine/`, taken from the `ply-wasm` artifact of a green CI run (WebAssembly is built in CI only):

```sh
cd web
npm ci
npm run dev      # or: npm run build (static export in web/out)
```

`npm run test` (Vitest), `npm run lint` and `npm run typecheck` run locally; Playwright, axe and Lighthouse run in CI.

## The Android app

The app is in `android/`: the website's Android build in a WebView, with the engine compiled by the NDK and reached through a JNI bridge. It is built and signed in CI only; each green run on `main` has a `ply-android-release` artifact with the APK. [ANDROID_PHONE.md](ANDROID_PHONE.md) explains how to install it on a phone and check it.

## CI

| Workflow | What it does |
|---|---|
| [ci.yml](../.github/workflows/ci.yml) | Builds `Debug` and `Release` on Ubuntu and runs the fast test tier, on every push and pull request. |
| [wasm.yml](../.github/workflows/wasm.yml) | Builds the engine to WebAssembly and checks its bench; builds and tests the website (Vitest, Playwright in Chromium and WebKit, axe, Lighthouse budgets); builds the Android app and tests it on an Android 14 emulator; deploys the website and checks the live site. |

## Making a release

Releases live in this repo's [Releases](https://github.com/AshikaM07/Chess/releases), **each one only with the owner's approval**:

1. Check `main` is green and the bench is 289924 (or the new number, logged).
2. Tag the commit and push the tag: `git tag vX.Y.Z && git push origin vX.Y.Z`.
3. CI ([wasm.yml](../.github/workflows/wasm.yml)) builds everything for the tag, signs the APK and AAB with the key in the repo's secrets (only on `main` and `v*` tags, never for pull requests), and creates the GitHub Release with both attached.
4. Check the release's APK: `apksigner verify --print-certs` must show the release key's certificate. Then point the README's download links at `releases/latest` if they don't already.

The screenshots in the README are in `docs/images/`.

## Repository safety (the repo is public)

- Pull requests from outside contributors need the owner's approval before any workflow runs, and get no secrets: signing and the Vercel deploy run only on pushes to `main` (and `v*` tags for signing).
- No workflow uses `pull_request_target`; workflows default to read-only permissions.
- GitHub secret scanning and push protection are on; `main` can't be force-pushed or deleted (admins included).
- The local pre-commit hook refuses the bot's config, signing keys, password files and Lichess tokens, and runs gitleaks over every commit's staged changes.
