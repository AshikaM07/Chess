#!/usr/bin/env bash
# One chunk of Phase 2's 10,000-game "done when" check (Weeks 16-17):
# main vs. the Week 14 build at 1+0.01, 2 games at a time, through sprt.sh
# (power, sleep and throttle guards) with no SPRT stop.
#
#   tools/gauntlet/run_chunk.sh <chunk_dir> <games> <main.exe> <week14.exe>
#
# Run it under tools/run_idle.py. Resumable: if <chunk_dir> already holds
# an interrupted match (config.json), it resumes it (SPRT_RESUME=1).
#
# Stops the match AT ONCE if a game ends by an illegal move or a crash
# (fastchess: "illegal move", "disconnects", "stalls", "crash", or a
# Termination other than normal / time forfeit / adjudication): that is a
# bug to fix, not a number to log. The game is in the PGN (start FEN and
# moves); the line that stopped it goes to STOPPED.txt. Exit code 3.
set -uo pipefail
DIR="$1"; GAMES="$2"; MAIN="$3"; OLD="$4"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mkdir -p "$DIR"; cd "$DIR"
RESUME=0; [ -f config.json ] && [ -f sprt_games.pgn ] && RESUME=1
SPRT_FIXED=1 SPRT_MAX_GAMES="$GAMES" SPRT_CONCURRENCY=2 SPRT_RESUME="$RESUME" \
SPRT_NEW_OPTS="option.Hash=64" SPRT_BASE_OPTS="option.Hash=64" \
    bash "$SCRIPT_DIR/sprt.sh" "$MAIN" "$OLD" 0 5 1+0.01 > wrapper.log 2>&1 &
RUN=$!
BAD='Finished game .*(illegal|disconnect|stall|crash|abandon)'
while kill -0 "$RUN" 2>/dev/null; do
    sleep 2
    if [ -f sprt.log ] && grep -qiE "$BAD" sprt.log; then
        taskkill //IM fastchess.exe //F > /dev/null 2>&1 || pkill -f fast-chess || true
        grep -iE "$BAD" sprt.log > STOPPED.txt
        echo "STOPPED: illegal move or crash -- see $DIR/STOPPED.txt"
        wait "$RUN" 2>/dev/null
        exit 3
    fi
done
wait "$RUN"; CODE=$?
tail -12 wrapper.log
exit $CODE
