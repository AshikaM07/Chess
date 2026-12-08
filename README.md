# Ply (source)

The private source of **Ply**, a chess engine written from scratch in C++ that runs natively, in the browser (WebAssembly) and on Android.

- **Public page:** [AshikaM07/Ply-Chess-Engine](https://github.com/AshikaM07/Ply-Chess-Engine) (README, screenshots, APK releases; no code).
  Its README is [docs/public/README.md](docs/public/README.md): the only copy, edited here and published with each release.
- **Website:** [ply-chess-engine.vercel.app](https://ply-chess-engine.vercel.app), deployed from this repo's CI.

## Where to start

| Doc | What's in it |
|---|---|
| [docs/DEVELOPING.md](docs/DEVELOPING.md) | Building and testing the engine, the website and the app; SPRT; CI; publishing a release |
| [docs/DESIGN.md](docs/DESIGN.md) | Why each decision was made, with predictions written first |
| [docs/LOG.md](docs/LOG.md) | What was done and measured, failures included |
| [docs/ANDROID_PHONE.md](docs/ANDROID_PHONE.md) | Installing and checking the app on a phone |

## Layout

```text
engine/            C++20 engine: src/ (board, search, eval, UCI), tests/ (GoogleTest)
web/               Next.js app: app/ (pages), components/, lib/ (engine bridge, PGN, storage), e2e/ (Playwright)
android/           Android app: WebView shell, JNI bridge, emulator tests
tools/             SPRT runner, gauntlet, Texel tuning, WASM and web helpers
docs/public/       the public README and its screenshots
.github/workflows/ CI: engine tests, WASM, website, Android, deploy
```

## Quick start

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
cd build && ctest --output-on-failure -LE slow
```

Everything else (the website, the APK, the slow tests, SPRT) is in [docs/DEVELOPING.md](docs/DEVELOPING.md).

## Licence

Copyright (c) 2026 Ashika Maji. All rights reserved. See [LICENSE](LICENSE).
