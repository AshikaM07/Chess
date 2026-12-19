#!/usr/bin/env bash
# Starts a command in DIR once the laptop has been on mains power (every
# tools/power_check.ps1 precondition) for two checks in a row, a minute apart:
# for a match or a data run that should wait for the charger.
#
# Usage: tools/when_plugged_in.sh DIR COMMAND [ARGS...]
#
# Cancels itself, starting nothing (docs/LOG.md, 2026-12-19: a scheduled start
# launched a second sprt.sh beside a match started by hand), if in DIR:
#   - a match or run is active: tools/sprt.sh's lock (.sprt.lock, held by a
#     live process) or the datagen runner's (run.lock);
#   - a match or run was started after this job was scheduled: both write
#     DIR/.last_start when they start, so a match started by hand and already
#     finished cancels the job too.
# The command's own lock still refuses a second start if the two race.
set -uo pipefail

DIR="${1:?usage: when_plugged_in.sh DIR COMMAND [ARGS...]}"
shift
[ $# -gt 0 ] || { echo "usage: when_plugged_in.sh DIR COMMAND [ARGS...]" >&2; exit 2; }
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$DIR" || exit 2
SCHEDULED="${PLUGGED_SCHEDULED:-$(date +%s)}"  # overridable for tests
POLL_S="${PLUGGED_POLL_S:-60}"

# 0 if DIR has an active match or run, or one started since SCHEDULED.
started_elsewhere() {
    local pid
    if [ -f .sprt.lock/pid ]; then
        pid="$(cat .sprt.lock/pid 2>/dev/null)"
        [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null && { echo "a match is running (sprt.sh PID $pid)"; return 0; }
    fi
    if [ -f run.lock ]; then
        pid="$(cat run.lock 2>/dev/null)"
        if [ -n "$pid" ] && python -c "import sys, psutil; sys.exit(0 if 'datagen.py' in ' '.join(psutil.Process(int(sys.argv[1])).cmdline()) else 1)" "$pid" 2>/dev/null; then
            echo "a data run is running (PID $pid)"; return 0
        fi
    fi
    if [ -f .last_start ] && [ "$(date -r .last_start +%s)" -ge "$SCHEDULED" ]; then
        echo "a match or run was started here at $(date -r .last_start '+%H:%M')"; return 0
    fi
    return 1
}

power_ok() {
    command -v powershell.exe >/dev/null 2>&1 || return 0
    [ "$(powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$SCRIPT_DIR/power_check.ps1" 2>/dev/null || echo "$SCRIPT_DIR/power_check.ps1")" 2>&1 | tr -d '\r')" = "OK" ]
}

echo "waiting for mains power to start in $(pwd): $*"
ok=0
while true; do
    if why="$(started_elsewhere)"; then
        echo "cancelled at $(date '+%H:%M'), nothing started: $why"
        exit 0
    fi
    if power_ok; then ok=$((ok + 1)); else ok=0; fi
    if [ "$ok" -ge 2 ]; then break; fi
    sleep "$POLL_S"
done
if why="$(started_elsewhere)"; then
    echo "cancelled at $(date '+%H:%M'), nothing started: $why"
    exit 0
fi
echo "on mains power: starting at $(date '+%H:%M')"
exec "$@"
