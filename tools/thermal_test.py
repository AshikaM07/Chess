"""Sustained-load test: does the machine hold its speed with N engines busy?

Runs N copies of the engine, each looping `bench` (depth 5) for the whole
test, and prints once a minute the mean nodes/second per engine over that
minute, as a % of the first minute. Used to pick the SPRT concurrency:
the highest N whose speed stays within ~5% of the start for the whole
run (DESIGN.md, timed-match preconditions).

Usage: python tools/thermal_test.py ENGINE THREADS [MINUTES]
Standard library only.
"""
import re
import subprocess
import sys
import threading
import time

engine, threads = sys.argv[1], int(sys.argv[2])
minutes = int(sys.argv[3]) if len(sys.argv) > 3 else 20
samples = []  # (timestamp, nps)
lock = threading.Lock()
stop = time.time() + minutes * 60


def loop():
    while time.time() < stop:
        out = subprocess.run([engine], input="bench\nquit\n", capture_output=True, text=True).stdout
        m = re.search(r"Nodes/second\s*:\s*(\d+)", out)
        if m:
            with lock:
                samples.append((time.time(), int(m.group(1))))


start = time.time()
workers = [threading.Thread(target=loop, daemon=True) for _ in range(threads)]
for w in workers:
    w.start()
first = None
for minute in range(1, minutes + 1):
    time.sleep(max(0.0, start + minute * 60 - time.time()))
    with lock:
        window = [n for t, n in samples if start + (minute - 1) * 60 <= t < start + minute * 60]
    if not window:
        print(f"minute {minute:2d}: no samples", flush=True)
        continue
    mean = sum(window) / len(window)
    first = first or mean
    print(f"minute {minute:2d}: {mean / 1e6:.3f}M nps per engine ({100 * mean / first:5.1f}% of minute 1, "
          f"{len(window)} benches)", flush=True)
for w in workers:
    w.join()
