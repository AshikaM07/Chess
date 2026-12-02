"""Run a command at Idle priority (Week 15's CPU limits).

    python tools/run_idle.py <command> [args...]

Windows: child processes inherit an Idle priority class, so a match run
through this keeps fastchess and both engines at Idle too.
"""
import subprocess, sys

import psutil

psutil.Process().nice(psutil.IDLE_PRIORITY_CLASS)
sys.exit(subprocess.call(sys.argv[1:]))
