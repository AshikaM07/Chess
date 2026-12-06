#!/usr/bin/env bash
# Build the WebAssembly engine (Phase 3, Weeks 1-2). Since 2026-12-06 WASM
# builds run only on CI (.github/workflows/wasm.yml); the local WSL setup
# that this script was first written for has been removed.
#
#   tools/wasm/build.sh [build_dir]      (default ~/ply-build)
#
# Needs emcc on PATH (emsdk_env.sh). The build directory should be on a
# Linux filesystem (in WSL, not /mnt/c: cross-filesystem I/O is slow).
# PLY_JOBS compile jobs (default 2, the LOW-CPU rule) at nice 19.
# Builds ply_wasm and unit_tests, then copies ply.js and ply.wasm -- the only
# files the web app needs -- into web/public/engine/ (git-ignored).
set -euo pipefail
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${1:-$HOME/ply-build}"
JOBS="${PLY_JOBS:-2}"
# Pinned Emscripten (DESIGN.md): local WSL and CI must build with the same one.
EMCC_VERSION="7.0.3"

have="$(emcc --version | head -1)"
echo "$have"
case "$have" in
    *") $EMCC_VERSION ("*) ;;
    *) echo "emcc is not the pinned $EMCC_VERSION (emsdk install $EMCC_VERSION && emsdk activate $EMCC_VERSION)"; exit 1 ;;
esac
emcmake cmake -S "$SRC" -B "$BUILD" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release > "$BUILD.configure.log" 2>&1 \
    || { tail -40 "$BUILD.configure.log"; exit 1; }
nice -n 19 cmake --build "$BUILD" --parallel "$JOBS" --target ply_wasm unit_tests
cp "$BUILD/engine/ply.js" "$BUILD/engine/ply.wasm" "$SRC/web/public/engine/"
ls -l "$SRC/web/public/engine/ply.js" "$SRC/web/public/engine/ply.wasm"
