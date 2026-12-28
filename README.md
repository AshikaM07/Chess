# Ply

**A chess engine written from scratch in C++, running in the browser (WASM) and natively on Android.**

**Play it:** [ply-chess-engine.vercel.app](https://ply-chess-engine.vercel.app). It works offline once installed, and nothing leaves your device.

**Android:** [download the APK](https://github.com/AshikaM07/Chess/releases/latest) from the latest release.

<p>
  <img src="docs/images/desktop-play.png" alt="Ply on a desktop: the board, Ply's view (score, best line, depth graph) and the move list" width="640">
  <img src="docs/images/phone-play.png" alt="Ply on a phone: the board, eval bar and Thinking panel" width="180">
  <img src="docs/images/phone-home.png" alt="Ply's Home screen on a phone: side, strength and clock" width="180">
</p>

## Highlights

All numbers are measured; the method and raw results for each are in [docs/LOG.md](docs/LOG.md).

| | |
|---|---|
| **Strength** | **≈ 2560 on the CCRL Blitz scale**, an estimate (2561, 95% range 2535–2586) from a 600-game gauntlet against three CCRL-rated engines on a laptop at 10+0.1. CCRL plays 2'+1" on its own hardware, so the transfer is an unmeasured bias, and phones are slower, so Ply plays weaker there. |
| **Neural-network eval** | The first NNUE net, trained on 8M positions of Ply's own self-play, beat Ply's hand-written eval by **+123.7 ± 25.6 Elo** (SPRT, 556 games at 10+0.1), and **+103.0 ± 19.2 Elo** at a phone-like 1+0.01 over 1,000 games. The current net, **ply-432d1a6d**, is trained on 8M positions of games played by that NNUE engine. It beat the first net by **+37.5 ± 13.7 Elo** (SPRT, 1,648 games at 10+0.1) and **+31.0 ± 19.3 Elo** at 1+0.01 over 1,000 games. Among six candidates (hidden 128, 256 and 512; the new data alone or pooled with the first 8M; two training targets), one was chosen by validation loss before any match: the new data alone did better than the pooled 16M, and a wider net didn't help. All of these are measured in self-play against Ply's own evals only, not ratings: the ≈ 2560 above is the hand-written eval's, and the nets get no rating estimate until a new gauntlet. NNUE is the default eval natively, on Android and on the website. |
| **Reliability** | **10,000 test games: 0 illegal moves, 0 crashes.** (4 time losses at a 1-second control, traced to system stalls; see the LOG.) |
| **Every engine change SPRT-tested** | Each search or eval change was kept only if a sequential probability ratio test (fastchess) accepted it; rejected ones are logged too. Example: Texel tuning, **+65.9 ± 19.1 Elo** over 1,040 games. |
| **One engine everywhere** | The bench (50 fixed positions, depth 5) gives **232,118 nodes** with the NNUE eval (the default everywhere) and **289,924** with the hand-written eval, identical natively, in WebAssembly and on Android; CI checks both on `main` and on pull requests. |
| **Offline** | The website installs as an app (PWA) and plays with no connection; the Android app is offline from its first launch. |
| **Fast pages** | Lighthouse (mobile, CI, median of 3): **99–100** on Home, Play and Analysis (LCP 0.9 s), 96 on Saved. Budgets fail the build if a page gets slower. |
| **Small** | Release APK **2.96 MB**. The Play page is 371 KB transferred, of which the engine is 118 KB. |
| **Native vs WASM** | On a Galaxy A05s: 287k nodes/s native, 160k in Chrome (WASM), **1.80×**. |

## Features

- **Play** against Ply as White, Black or random, at four strengths (Easy, Medium, Hard, Max), by tapping or dragging.
- **Thinking panel:** eval bar, score in words, best line, depth, speed, and a graph of search depth over time.
- **Clocks:** 3+2, 5+3, 10+5, or a fixed time per move.
- **Saved games:** every finished game is stored on the device.
- **PGN** import (with line-and-column errors) and export (copy or download).
- **Analysis:** step through any saved or imported game with Ply analysing each position.
- **Offline**, installable, light and dark themes, keyboard and screen-reader accessible.
- **Android app:** the same UI with the engine compiled natively.

## Architecture

```mermaid
flowchart LR
    E["C++20 engine<br/>(engine/src)"]
    E --> N["Native build<br/>tests, bench, SPRT, Lichess bot"]
    E --> W["WebAssembly (Emscripten)<br/>in a Web Worker"]
    E --> A["Android NDK library<br/>through a JNI bridge"]
    W --> S["Website<br/>Next.js static export on Vercel"]
    A --> P["Android app<br/>same web UI in a WebView"]
    S -. "same UI" .- P
```

- **One engine, three targets.** The same C++ builds natively (for testing and matches), to WebAssembly (the website, run in a Web Worker so the page never blocks), and with the Android NDK (the app talks to it through a small JNI bridge).
- **All chess logic lives in the engine.** Move legality, SAN, reading SAN back, game end: the UI asks the engine and never reimplements a rule. A new engine feature reaches the website and the app at once, and nothing chess-specific is written in TypeScript or Kotlin.
- **The website** is a Next.js static export with no server code: everything runs on the device, and games are stored in IndexedDB.

## Engine techniques

| Area | Techniques | Source |
|---|---|---|
| Board | Bitboards, magic bitboards for sliders, legal move generation with pin and check masks, Zobrist hashing | [bitboard.cpp](engine/src/bitboard.cpp), [magic.cpp](engine/src/magic.cpp), [zobrist.cpp](engine/src/zobrist.cpp) |
| Search | Alpha-beta in negamax form, iterative deepening, principal variation search, aspiration windows | [search.cpp](engine/src/search.cpp#L460), [searchRoot](engine/src/search.cpp#L754) |
| Pruning and reductions | Null-move pruning, late move reductions, reverse futility and futility pruning | [search.cpp](engine/src/search.cpp#L538) |
| Move ordering | Hash move, MVV-LVA captures, killer moves, history heuristic | [search.cpp](engine/src/search.cpp#L326) |
| Quiescence | Captures to quiet positions, with losing captures (negative SEE) skipped | [quiescence](engine/src/search.cpp#L390), [see.cpp](engine/src/see.cpp) |
| Transposition table | Always-replace entries, mate scores adjusted by ply | [tt.cpp](engine/src/tt.cpp) |
| Draws and time | Repetition and fifty-move detection, soft and hard time limits | [search.cpp](engine/src/search.cpp#L784) |
| Evaluation | Tapered middlegame/endgame eval: material, piece-square tables, pawn structure (isolated, passed; pawn hash table), mobility, bishop pair | [eval.cpp](engine/src/eval.cpp) |
| Neural-network eval (NNUE) | 768 → 256 × 2 → 1, integer inference (int16, AVX2 / NEON / WASM SIMD paths equal to scalar), an accumulator stack updated on make/unmake, trained in PyTorch on self-play data | [nnue.h](engine/src/nnue.h), [tools/nnue](tools/nnue) |
| Tuning | Texel tuning of the eval weights on quiet positions from 15,671 of Ply's own games | [tools/texel](tools/texel), [eval_weights.h](engine/src/eval_weights.h) |
| Protocol | UCI, plus `bench`, `legalmoves`, `san` and `fromsan` for the apps | [uci.cpp](engine/src/uci.cpp) |

Each technique has a "why" entry in [docs/DESIGN.md](docs/DESIGN.md) and its measured effect in [docs/LOG.md](docs/LOG.md). The bench can switch search features off one at a time (`bench 5 -lmr`) to measure each in a single binary.

## How it's tested

| Layer | What runs | Where |
|---|---|---|
| Move generation | **Perft** on the 6 standard positions (depth 6 from the start, 5 elsewhere); the new generator diffed move-for-move against the old one | GoogleTest, CI |
| Search | Alpha-beta checked against a plain reference negamax, move for move and score for score | GoogleTest, CI |
| Strength | **SPRT** for every engine change; a 600-game CCRL gauntlet; 10,000 games for illegal moves and crashes | fastchess, laptop |
| Rules in the apps | **chess.js cross-checks:** 19,574 positions and 19,536 SAN moves, **0 differences**; 2,200 PGN round trips (2,000 Lichess games, CC0) | Vitest, CI |
| UI | 236 component tests | Vitest, CI |
| Full games | Two complete games through the UI (tapping and dragging) against the real engine, in Chromium and in WebKit at iPhone size | Playwright, CI |
| Accessibility | axe on every page, at every level, in both themes | Playwright + axe, CI |
| Performance | Lighthouse budgets on every page, locally and on the live site after each deploy | CI |
| Offline | A whole game in airplane mode, and installability | Playwright, CI and live |
| Android | Kotlin unit tests; on an Android 14 emulator: a game, rotation, background and return, resume from storage, and the bench | GitHub Actions |

## Download

| | |
|---|---|
| **Website** | [ply-chess-engine.vercel.app](https://ply-chess-engine.vercel.app): plays in a modern browser on a phone or computer; install it from the browser's menu to play offline. |
| **Android** | [The APK from the latest release](https://github.com/AshikaM07/Chess/releases/latest), for Android 8.0 or newer. |

**Installing the APK:** open it on the phone, and allow your browser or file manager to install apps when Android asks. Play Protect may not recognise the app, as it isn't from the Play Store yet: choose **More details → Install anyway**. A new version installs over the old one and keeps your saved games.

Bug reports and suggestions are welcome in [Issues](https://github.com/AshikaM07/Chess/issues).

## Build and run

Everything is built and tested by CI ([ci.yml](.github/workflows/ci.yml) for the engine on every branch; [wasm.yml](.github/workflows/wasm.yml) for WebAssembly, the website, the Android app and the deploy, on `main`). The native engine builds with CMake:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
cd build && ctest --output-on-failure -LE slow
```

The website, the Android app, the slow tests, SPRT and releases are in [docs/DEVELOPING.md](docs/DEVELOPING.md).

## Project structure

```text
engine/            C++20 engine: src/ (board, search, eval, UCI), tests/ (GoogleTest)
web/               Next.js app: app/ (pages), components/, lib/ (engine bridge, PGN, storage), e2e/ (Playwright)
android/           Android app: WebView shell, JNI bridge, emulator tests
tools/             SPRT runner, gauntlet, Texel tuning, WASM and web helpers
docs/DEVELOPING.md building, testing, SPRT, CI and releases
docs/DESIGN.md     why each decision was made, with predictions written first
docs/LOG.md        what was done and measured, failures included
.github/workflows/ CI: engine tests, WASM, website, Android, deploy
```

## What's next

Planned, not built yet:

- **Play like a human:** a mode that plays at a chosen rating, the way people at that rating play.
- **"Why?":** a button that explains a move, Ply's or yours, in plain language.

## Licence

Copyright (c) 2026 Ashika Maji. All rights reserved. No licence is granted to use, copy, modify or distribute this software; see [LICENSE](LICENSE). The name "Ply" and the Ply logo are not licensed for reuse.

### Credits

- **Fonts:** Inter and JetBrains Mono (SIL Open Font License 1.1).
- **Frameworks:** React and Next.js (MIT).
- **Piece-square tables** start from Ronald Friederich's PeSTO tables (via the Chess Programming Wiki), then Texel-tuned.
- **Test games:** 2,000 games from the Lichess database (CC0).
- **Gauntlet opponents:** Weiss, Inanis and Blunder, with ratings from the CCRL Blitz list.
- **Tools:** Emscripten, the Android NDK, GoogleTest, fastchess, Playwright, Vitest, axe, Lighthouse, and chess.js (tests only).

## Author

**Ashika Maji**, [github.com/AshikaM07](https://github.com/AshikaM07)
