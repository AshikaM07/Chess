#!/usr/bin/env bash
# Runs a Sequential Probability Ratio Test between two UCI engines using
# fastchess (https://github.com/Disservin/fastchess -- install via
# `winget install Disservin.FastChess` or your platform's equivalent).
#
# Usage: tools/sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]
#
#   new_engine, base_engine  paths to UCI engine binaries (e.g. uci_engine.exe)
#   elo0, elo1               SPRT bounds in nElo (default: 0, 5). See
#                             docs/DESIGN.md "Choosing SPRT bounds": [0, 5]
#                             asks "is this clearly better?"; [-3, 1] asks
#                             "is this at least not harmful?"
#   tc                       time control, Cute Chess format (default: 10+0.1)
#   book                     EPD opening book (default: tools/openings.epd)
#
# Games run with every core busy, so anything that stalls the machine shows
# up as games lost on time, and those corrupt the result. Two safeguards:
#   - On Windows, the machine is kept awake for the duration of the run.
#     A sleep mid-match once caused 154 time losses (see docs/LOG.md,
#     Weeks 5-6). This does NOT stop a closed laptop lid or a manual sleep.
#   - After the match, any time losses are counted and reported loudly
#     instead of being buried in the log.
#   - On a laptop, it refuses to start while running on battery: a
#     throttled CPU cost a pilot match 20 time losses in 86 games and timed
#     out the slow perft tests (docs/LOG.md, king safety). Override with
#     SPRT_ALLOW_BATTERY=1.
set -euo pipefail

if [ "${SPRT_ALLOW_BATTERY:-0}" != "1" ] && command -v powershell.exe >/dev/null 2>&1; then
    # Win32_Battery.BatteryStatus: 1 = discharging; no battery = no output.
    BATTERY_STATUS="$(powershell.exe -NoProfile -Command \
        "(Get-CimInstance Win32_Battery).BatteryStatus" 2>/dev/null | tr -d '\r' || true)"
    if [ "$BATTERY_STATUS" = "1" ]; then
        echo "Refusing to start: running on battery (CPU likely throttled). Plug in," >&2
        echo "or set SPRT_ALLOW_BATTERY=1 to run anyway." >&2
        exit 1
    fi
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

NEW_ENGINE="${1:?usage: sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]}"
BASE_ENGINE="${2:?usage: sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]}"
ELO0="${3:-0}"
ELO1="${4:-5}"
TC="${5:-10+0.1}"
BOOK="${6:-$SCRIPT_DIR/openings.epd}"

CONCURRENCY="${SPRT_CONCURRENCY:-$(nproc 2>/dev/null || echo 1)}"
LOG_FILE="${SPRT_LOG:-sprt.log}"

KEEPAWAKE_PID=""
if command -v powershell.exe >/dev/null 2>&1; then
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$SCRIPT_DIR/keep_awake.ps1" &
    KEEPAWAKE_PID=$!
    trap '[ -n "$KEEPAWAKE_PID" ] && kill "$KEEPAWAKE_PID" 2>/dev/null || true' EXIT
fi

fast-chess \
    -engine cmd="$NEW_ENGINE" name=new \
    -engine cmd="$BASE_ENGINE" name=base \
    -openings file="$BOOK" format=epd order=random \
    -each tc="$TC" \
    -sprt elo0="$ELO0" elo1="$ELO1" alpha=0.05 beta=0.05 \
    -rounds 2000 -games 2 -repeat \
    -concurrency "$CONCURRENCY" \
    -pgnout file=sprt_games.pgn 2>&1 | tee "$LOG_FILE"

TIME_LOSSES=$(grep -c 'loses on time' "$LOG_FILE" || true)
GAMES=$(grep -c 'Finished game' "$LOG_FILE" || true)
if [ "${TIME_LOSSES:-0}" -gt 0 ]; then
    echo
    echo "WARNING: $TIME_LOSSES of $GAMES games were lost on time."
    echo "Time losses are noise, not signal. Check whether the machine slept"
    echo "or was busy during the run before trusting this result."
fi
