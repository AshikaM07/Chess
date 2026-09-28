#!/usr/bin/env bash
# Runs a Sequential Probability Ratio Test between two UCI engines using
# fastchess (https://github.com/Disservin/fastchess -- install via
# `winget install Disservin.FastChess` or your platform's equivalent).
#
# Usage: tools/sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc]
#
#   new_engine, base_engine  paths to UCI engine binaries (e.g. uci_engine.exe)
#   elo0, elo1               SPRT bounds in nElo (default: 0, 5 -- "is this
#                             at least a small, real improvement")
#   tc                       time control, Cute Chess format (default: 10+0.1)
#
# No opening book is wired in yet (every game starts from the standard
# position; -repeat alternates colors) -- fine for a quick "does this
# change actually help" check, not a substitute for a real opening suite
# once Elo measurements start mattering for real. See docs/LOG.md.
set -euo pipefail

NEW_ENGINE="${1:?usage: sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc]}"
BASE_ENGINE="${2:?usage: sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc]}"
ELO0="${3:-0}"
ELO1="${4:-5}"
TC="${5:-10+0.1}"

CONCURRENCY="${SPRT_CONCURRENCY:-$(nproc 2>/dev/null || echo 1)}"

fast-chess \
    -engine cmd="$NEW_ENGINE" name=new \
    -engine cmd="$BASE_ENGINE" name=base \
    -each tc="$TC" \
    -sprt elo0="$ELO0" elo1="$ELO1" alpha=0.05 beta=0.05 \
    -rounds 2000 -games 2 -repeat \
    -concurrency "$CONCURRENCY" \
    -pgnout file=sprt_games.pgn
