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
#   book                     EPD opening book (default: tools/openings_balanced.epd,
#                             500 independent positions; the 30-line
#                             tools/openings.epd made games correlated --
#                             design effect 3-8 -- see docs/LOG.md)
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
#   - Throttling guard, mid-run: bench nodes/second is sampled after the
#     first 50 games (the baseline, under match load) and then every 500;
#     after two consecutive samples more than 10% below the baseline the
#     match is stopped and marked invalid (one low sample can be a brief
#     dip that recovers; a real throttle stays down). A thermally throttled run once lost over a ply of
#     depth halfway through with no time losses at all (docs/LOG.md).
#     After the match, average depth per 500-game block is reported too.
#   - Concurrency defaults to 8, the measured sustainable thread count on
#     this machine (DESIGN.md, timed-match preconditions: 12 threads fell
#     to ~70% speed after 13 minutes; 8 held for 30), not every core.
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
    # The vendor's "Silent" scheme caps the fan and throttled a whole match
    # (docs/LOG.md); it has also switched itself back on unnoticed. Require
    # the "Performance" scheme (DESIGN.md, timed-match preconditions).
    POWER_SCHEME="$(powershell.exe -NoProfile -Command "powercfg /getactivescheme" 2>/dev/null |
                    tr -d '\r' || true)"
    if [ -n "$POWER_SCHEME" ] && ! echo "$POWER_SCHEME" | grep -q "(Performance)"; then
        echo "Refusing to start: active power scheme is not Performance:" >&2
        echo "  $POWER_SCHEME" >&2
        echo "Run 'powercfg /setactive <Performance GUID>' (see powercfg /list)," >&2
        echo "or set SPRT_ALLOW_BATTERY=1 to skip the power checks." >&2
        exit 1
    fi
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

NEW_ENGINE="${1:?usage: sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]}"
BASE_ENGINE="${2:?usage: sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]}"
ELO0="${3:-0}"
ELO1="${4:-5}"
TC="${5:-10+0.1}"
BOOK="${6:-$SCRIPT_DIR/openings_balanced.epd}"

CONCURRENCY="${SPRT_CONCURRENCY:-8}"
LOG_FILE="${SPRT_LOG:-sprt.log}"

KEEPAWAKE_PID=""
if command -v powershell.exe >/dev/null 2>&1; then
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$SCRIPT_DIR/keep_awake.ps1" &
    KEEPAWAKE_PID=$!
    trap '[ -n "$KEEPAWAKE_PID" ] && kill "$KEEPAWAKE_PID" 2>/dev/null || true' EXIT
fi

bench_nps() {
    echo -e "bench\nquit" | "$BASE_ENGINE" | sed -n 's/^Nodes\/second *: *//p' | tr -d '\r'
}

fast-chess \
    -engine cmd="$NEW_ENGINE" name=new \
    -engine cmd="$BASE_ENGINE" name=base \
    -openings file="$BOOK" format=epd order=random \
    -each tc="$TC" \
    -sprt elo0="$ELO0" elo1="$ELO1" alpha=0.05 beta=0.05 \
    -rounds 2000 -games 2 -repeat \
    -concurrency "$CONCURRENCY" \
    -pgnout file=sprt_games.pgn > "$LOG_FILE" 2>&1 &
FASTCHESS_PID=$!

BASELINE_NPS=""
NEXT_CHECK=50
LOW_SAMPLES=0
ABORTED=0
while kill -0 "$FASTCHESS_PID" 2>/dev/null; do
    sleep 20
    FINISHED=$(grep -c 'Finished game' "$LOG_FILE" || true)
    if [ "${FINISHED:-0}" -ge "$NEXT_CHECK" ]; then
        NPS="$(bench_nps)"
        if [ -z "$BASELINE_NPS" ]; then
            BASELINE_NPS="$NPS"
            echo "throttle guard: baseline $BASELINE_NPS nps after $FINISHED games"
            NEXT_CHECK=500
        else
            echo "throttle guard: $NPS nps after $FINISHED games ($((100 * NPS / BASELINE_NPS))% of baseline)"
            if [ $((NPS * 10)) -lt $((BASELINE_NPS * 9)) ]; then
                LOW_SAMPLES=$((LOW_SAMPLES + 1))
            else
                LOW_SAMPLES=0
            fi
            if [ "$LOW_SAMPLES" -ge 2 ]; then
                echo "ABORT: bench speed more than 10% below the baseline twice in a row --" \
                     "machine throttling. This run is invalid; fix cooling/concurrency and rerun."
                kill "$FASTCHESS_PID" 2>/dev/null || true
                ABORTED=1
                break
            fi
            NEXT_CHECK=$((NEXT_CHECK + 500))
        fi
    fi
done
wait "$FASTCHESS_PID" 2>/dev/null || true
cat "$LOG_FILE"

# Average depth per 500-game block, from the PGN's "score/depth time"
# comments: a drop between blocks means the machine changed mid-run.
if command -v python >/dev/null 2>&1 && [ -f sprt_games.pgn ]; then
    python "$SCRIPT_DIR/depth_by_block.py" sprt_games.pgn || true
fi
if [ "$ABORTED" = "1" ]; then
    echo "RESULT INVALID: aborted by the throttling guard."
    exit 2
fi

TIME_LOSSES=$(grep -c 'loses on time' "$LOG_FILE" || true)
GAMES=$(grep -c 'Finished game' "$LOG_FILE" || true)
if [ "${TIME_LOSSES:-0}" -gt 0 ]; then
    echo
    echo "WARNING: $TIME_LOSSES of $GAMES games were lost on time."
    echo "Time losses are noise, not signal. Check whether the machine slept"
    echo "or was busy during the run before trusting this result."
fi
