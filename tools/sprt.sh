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
#   - Power preconditions (tools/power_check.ps1): on AC, Windows plan
#     Performance, ASUS Armoury Crate in Performance mode, lid open
#     (internal display active). Refuses to start otherwise, and stops
#     the match if any of them changes at a throttle-guard sample.
#   - On a laptop, it refuses to start while running on battery: a
#     throttled CPU cost a pilot match 20 time losses in 86 games and timed
#     out the slow perft tests (docs/LOG.md, king safety). Override with
#     SPRT_ALLOW_BATTERY=1.
#   - Throttling guard, mid-run: the base engine's own nodes/second in
#     the match games (tools/match_nps.py, from the PGN's per-move node
#     counts). Warm-up: no baseline until the match has run
#     SPRT_WARMUP_S seconds (default 1800) AND SPRT_WARMUP_GAMES games
#     (default 200), whichever comes later; the baseline is then the next
#     50 games -- not the cool machine: sustained speed on this laptop is
#     about 60-75% of cool speed, so a cool baseline stopped every long
#     match and protected nothing (docs/LOG.md, futility; 2026-12-26).
#     Then every 500 games, the same over the games since the last sample.
#     A sample under SPRT_LOW_PCT (default 85) percent of the baseline is
#     low; two low samples in a row stop the match and mark it invalid (one
#     low sample can be a brief dip that recovers; a real throttle stays
#     down). ONE baseline per match:
#     it, the low-sample count and the last sample's game are kept in
#     .guard_state, and SPRT_RESUME=1 carries them on (the first sample after
#     a resume spans the stop). A match that stopped before its baseline
#     was taken does its warm-up again after the resume. Policy: docs/DESIGN.md, "The
#     throttle guard". A thermally throttled run once lost over a ply
#     of depth halfway through with no time losses at all (docs/LOG.md).
#     The guard used to time a separate `bench` run instead; on this
#     hybrid CPU that measured which core the bench landed on, and stopped
#     a healthy match (docs/LOG.md, PVS). After the match, average depth
#     per 500-game block is reported too.
#   - SPRT_RESUME=1 resumes the last interrupted match from fastchess's
#     config.json (same engines, bounds and book; the arguments are then
#     ignored) and keeps appending to its PGN. Otherwise the previous
#     run's config.json and sprt_games.pgn are moved aside to *.prev, so a
#     new match never mixes its games with an old one's.
#   - Gauntlet use (Weeks 16-17): SPRT_FIXED=1 plays exactly SPRT_MAX_GAMES
#     games with no SPRT stop. SPRT_NEW_OPTS / SPRT_BASE_OPTS add fastchess
#     engine settings (e.g. "option.Hash=64"). SPRT_GUARD_ENGINE (new|base,
#     default base) is the engine whose in-game nps the throttle guard reads
#     -- in a gauntlet, ours, since an anchor's node counts aren't ours to
#     trust. SPRT_GUARD_EVERY (default 500) is the games between samples.
#     SPRT_BOOK_ORDER=sequential plays the book in file order.
#   - Concurrency defaults to 8, the measured sustainable thread count on
#     this machine (DESIGN.md, timed-match preconditions: 12 threads fell
#     to ~70% speed after 13 minutes; 8 held for 30), not every core.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# One match per folder (docs/LOG.md, 2026-12-19: a scheduled start launched a
# second sprt.sh beside a running match and moved its config.json aside).
# The lock is a directory (mkdir is atomic) holding this script's PID. A
# second start while the holder is alive refuses and exits before touching
# any file; a lock left by a process that no longer exists is taken over.
# tools/when_plugged_in.sh reads the same lock.
LOCK_DIR=.sprt.lock
if ! mkdir "$LOCK_DIR" 2>/dev/null; then
    HOLDER="$(cat "$LOCK_DIR/pid" 2>/dev/null || true)"
    if [ -n "$HOLDER" ] && kill -0 "$HOLDER" 2>/dev/null; then
        echo "Refusing to start: a match is already running in $(pwd) (sprt.sh PID $HOLDER)." >&2
        exit 3
    fi
    echo "Taking over a stale lock (PID ${HOLDER:-unknown} is gone)." >&2
    rm -rf "$LOCK_DIR"
    mkdir "$LOCK_DIR" || { echo "Refusing to start: couldn't take the lock in $(pwd)" >&2; exit 3; }
fi
echo $$ > "$LOCK_DIR/pid"
KEEPAWAKE_PID=""
cleanup() {
    [ -n "$KEEPAWAKE_PID" ] && kill "$KEEPAWAKE_PID" 2>/dev/null || true
    rm -rf "$LOCK_DIR"
}
trap cleanup EXIT

# Power preconditions (tools/power_check.ps1): on AC, Windows plan
# Performance, Armoury Crate in Performance mode, lid open (internal display
# active). Checked before the match and again at every throttle-guard
# sample. SPRT_ALLOW_BATTERY=1 skips them.
power_ok() {
    [ "${SPRT_ALLOW_BATTERY:-0}" = "1" ] && return 0
    command -v powershell.exe >/dev/null 2>&1 || return 0
    POWER_REPORT="$(powershell.exe -NoProfile -ExecutionPolicy Bypass -File \
        "$(cygpath -w "$SCRIPT_DIR/power_check.ps1" 2>/dev/null || echo "$SCRIPT_DIR/power_check.ps1")" \
        2>&1 | tr -d '\r')"
    [ "$POWER_REPORT" = "OK" ]
}
if ! power_ok; then
    echo "Refusing to start: power preconditions not met:" >&2
    echo "$POWER_REPORT" | sed 's/^/  /' >&2
    echo "Fix them (DESIGN.md, timed-match preconditions), or set SPRT_ALLOW_BATTERY=1." >&2
    exit 1
fi

# When a match last started here (past the lock and the power checks):
# tools/when_plugged_in.sh cancels a job scheduled before it.
touch .last_start

NEW_ENGINE="${1:?usage: sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]}"
BASE_ENGINE="${2:?usage: sprt.sh <new_engine> <base_engine> [elo0] [elo1] [tc] [book]}"
ELO0="${3:-0}"
ELO1="${4:-5}"
TC="${5:-10+0.1}"
BOOK="${6:-$SCRIPT_DIR/openings_balanced.epd}"

CONCURRENCY="${SPRT_CONCURRENCY:-8}"
# SPRT_MAX_GAMES caps the match (default 4000); an undecided SPRT at the cap
# is logged with its interval as it stands.
MAX_GAMES="${SPRT_MAX_GAMES:-4000}"
LOG_FILE="${SPRT_LOG:-sprt.log}"
GUARD_ENGINE="${SPRT_GUARD_ENGINE:-base}"
GUARD_EVERY="${SPRT_GUARD_EVERY:-500}"
SPRT_ARGS=(-sprt elo0="$ELO0" elo1="$ELO1" alpha=0.05 beta=0.05)
[ "${SPRT_FIXED:-0}" = "1" ] && SPRT_ARGS=()

if command -v powershell.exe >/dev/null 2>&1; then
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$SCRIPT_DIR/keep_awake.ps1" &
    KEEPAWAKE_PID=$!  # stopped by cleanup (the EXIT trap above)
fi

PGN_FILE=sprt_games.pgn
pgn_games() {
    if [ -f "$PGN_FILE" ]; then grep -c '^\[Event ' "$PGN_FILE" || true; else echo 0; fi
}
# The guarded engine's nodes/second over games [first, last) of this run.
match_nps() {
    python "$SCRIPT_DIR/match_nps.py" "$PGN_FILE" "$GUARD_ENGINE" $((PGN_START + $1)) $((PGN_START + $2)) |
        tr -d '\r'
}

if [ "${SPRT_RESUME:-0}" = "1" ]; then
    [ -f config.json ] || { echo "SPRT_RESUME=1 but there is no config.json to resume" >&2; exit 1; }
    # Matches started before the nps guard didn't record node counts.
    python -c "import json; c = json.load(open('config.json')); c['pgn']['track_nodes'] = True; json.dump(c, open('config.json', 'w'), indent=4)"
    PGN_START=$(pgn_games)
    echo "resuming from config.json ($PGN_START games already in $PGN_FILE)"
    fast-chess -config file=config.json > "$LOG_FILE" 2>&1 &
else
    for f in config.json "$PGN_FILE" .guard_state; do [ -f "$f" ] && mv -f "$f" "$f.prev"; done
    PGN_START=0
    fast-chess \
        -engine cmd="$NEW_ENGINE" name=new ${SPRT_NEW_OPTS:-} \
        -engine cmd="$BASE_ENGINE" name=base ${SPRT_BASE_OPTS:-} \
        -openings file="$BOOK" format=epd order="${SPRT_BOOK_ORDER:-random}" \
        -each tc="$TC" \
        ${SPRT_ARGS[@]+"${SPRT_ARGS[@]}"} \
        -rounds $((MAX_GAMES / 2)) -games 2 -repeat \
        -concurrency "$CONCURRENCY" \
        -pgnout file="$PGN_FILE" nodes=true > "$LOG_FILE" 2>&1 &
fi
FASTCHESS_PID=$!
START_TIME=$(date +%s)
WARMUP_S="${SPRT_WARMUP_S:-1800}"
WARMUP_GAMES="${SPRT_WARMUP_GAMES:-200}"
LOW_PCT="${SPRT_LOW_PCT:-85}"
WARM_AT=""  # the game at which the warm-up ended; the baseline is the next 50

BASELINE_NPS=""
NEXT_CHECK=50
LAST_CHECK=0
LOW_SAMPLES=0
ABORTED=0
# The match's guard state (game numbers are absolute, in the PGN):
# "baseline low_samples last_check".
save_guard_state() {
    echo "$BASELINE_NPS $LOW_SAMPLES $((PGN_START + LAST_CHECK))" > .guard_state
}
if [ "${SPRT_RESUME:-0}" = "1" ] && [ -f .guard_state ]; then
    read -r BASELINE_NPS LOW_SAMPLES SAVED_CHECK < .guard_state
    LAST_CHECK=$((SAVED_CHECK - PGN_START))
    NEXT_CHECK=$((LAST_CHECK + GUARD_EVERY))
    echo "throttle guard: the match's baseline $BASELINE_NPS nps kept; $LOW_SAMPLES low sample(s) so far;" \
         "next sample over games $SAVED_CHECK-$((SAVED_CHECK + GUARD_EVERY))"
fi
LAST_TICK=$(date +%s)
while kill -0 "$FASTCHESS_PID" 2>/dev/null; do
    sleep 20
    # The machine was suspended (Modern Standby) if far more than the 20 s
    # slept has passed: every running game froze mid-move, and those moves'
    # times are meaningless. On 2026-12-01 a run slept for 459 s, 585 s and
    # 1 h 55 min without any other guard noticing (docs/LOG.md, 14c-1).
    NOW=$(date +%s)
    if [ $((NOW - LAST_TICK)) -gt 90 ]; then
        echo "ABORT: the machine was suspended for about $((NOW - LAST_TICK - 20)) s mid-run" \
             "(sleep / Modern Standby). This run is invalid; restart it once the machine stays awake."
        kill "$FASTCHESS_PID" 2>/dev/null || true
        ABORTED=1
        break
    fi
    LAST_TICK=$NOW
    # Every power precondition, every loop (tools/power_check.ps1): Armoury
    # Crate switches the plan to Silent on its own, and a brief mains dropout
    # (four on 2026-12-01) switches it for a second or two. A failure stops
    # the match, which can be resumed with SPRT_RESUME=1 once it's fixed.
    if ! power_ok; then
        echo "ABORT: power preconditions changed mid-run at game $(( $(pgn_games) - PGN_START )):"
        echo "$POWER_REPORT" | sed 's/^/  /'
        echo "  Fix them, then resume with SPRT_RESUME=1."
        kill "$FASTCHESS_PID" 2>/dev/null || true
        ABORTED=1
        break
    fi
    FINISHED=$(( $(pgn_games) - PGN_START ))
    if [ -z "$BASELINE_NPS" ]; then
        # Baseline: the warmed-up machine's speed, over the 50 games after
        # the warm-up (WARMUP_S seconds and WARMUP_GAMES games, both).
        if [ -z "$WARM_AT" ] && [ $(( $(date +%s) - START_TIME )) -ge "$WARMUP_S" ] \
            && [ "$FINISHED" -ge "$WARMUP_GAMES" ]; then
            WARM_AT=$FINISHED
            echo "throttle guard: warm-up done at game $((PGN_START + WARM_AT)) after" \
                 "$(( $(date +%s) - START_TIME ))s; baseline over the next 50 games"
        fi
        if [ -n "$WARM_AT" ] && [ "$FINISHED" -ge $((WARM_AT + 50)) ]; then
            if ! power_ok; then
                echo "ABORT: power preconditions changed mid-run at game $FINISHED:"
                echo "$POWER_REPORT" | sed 's/^/  /'
                echo "  Fix them, then resume with SPRT_RESUME=1."
                kill "$FASTCHESS_PID" 2>/dev/null || true
                ABORTED=1
                break
            fi
            BASELINE_NPS="$(match_nps "$WARM_AT" "$FINISHED")"
            echo "throttle guard: baseline $BASELINE_NPS nps ($GUARD_ENGINE engine, in-game) over games" \
                 "$((PGN_START + WARM_AT))-$((PGN_START + FINISHED))"
            [ "${BASELINE_NPS:-0}" -gt 0 ] || { echo "throttle guard: no node counts in the PGN" >&2; BASELINE_NPS=""; }
            LAST_CHECK=$FINISHED
            NEXT_CHECK=$((FINISHED + GUARD_EVERY))
            [ -n "$BASELINE_NPS" ] && save_guard_state
        fi
    elif [ "$FINISHED" -ge "$NEXT_CHECK" ]; then
        if ! power_ok; then
            echo "ABORT: power preconditions changed mid-run at game $FINISHED:"
            echo "$POWER_REPORT" | sed 's/^/  /'
            echo "  Fix them, then resume with SPRT_RESUME=1."
            kill "$FASTCHESS_PID" 2>/dev/null || true
            ABORTED=1
            break
        fi
        NPS="$(match_nps "$LAST_CHECK" "$FINISHED")"
        echo "throttle guard: $NPS nps over games $((PGN_START + LAST_CHECK))-$((PGN_START + FINISHED))" \
             "($((100 * NPS / BASELINE_NPS))% of baseline)"
        if [ $((NPS * 100)) -lt $((BASELINE_NPS * LOW_PCT)) ]; then
            LOW_SAMPLES=$((LOW_SAMPLES + 1))
        else
            LOW_SAMPLES=0
        fi
        if [ "$LOW_SAMPLES" -ge 2 ]; then
            echo "ABORT: in-game speed under ${LOW_PCT}% of the baseline twice in a row --" \
                 "machine throttling. This run is invalid; fix cooling/concurrency and rerun."
            kill "$FASTCHESS_PID" 2>/dev/null || true
            ABORTED=1
            break
        fi
        LAST_CHECK=$FINISHED
        NEXT_CHECK=$((NEXT_CHECK + GUARD_EVERY))
        save_guard_state
    fi
done
wait "$FASTCHESS_PID" 2>/dev/null || true
cat "$LOG_FILE"

# Average depth per 500-game block, from the PGN's "score/depth time"
# comments: a drop between blocks means the machine changed mid-run.
if command -v python >/dev/null 2>&1 && [ -f "$PGN_FILE" ]; then
    python "$SCRIPT_DIR/depth_by_block.py" "$PGN_FILE" || true
fi
if [ "$ABORTED" = "1" ]; then
    echo "RESULT INVALID: aborted by the throttling or power-scheme guard."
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
