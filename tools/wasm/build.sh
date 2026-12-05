#!/usr/bin/env bash
# Build the WebAssembly engine (Phase 3, Weeks 1-2), in WSL locally or on CI.
#
#   tools/wasm/build.sh [build_dir]      (default ~/ply-build)
#
# Needs emcc on PATH (emsdk_env.sh). The source stays where it is (/mnt/c
# locally); the build directory should be on the Linux filesystem, because
# cross-filesystem I/O is slow. 2 compile jobs at nice 19 (LOW-CPU rules).
# Builds ply_wasm and unit_tests, then copies ply.js and ply.wasm -- the only
# files the web app needs -- into web/engine/ (git-ignored).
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
cp "$BUILD/engine/ply.js" "$BUILD/engine/ply.wasm" "$SRC/web/engine/"
ls -l "$SRC/web/engine/ply.js" "$SRC/web/engine/ply.wasm"
