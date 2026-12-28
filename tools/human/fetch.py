"""Lichess monthly PGN downloads for Phase 5 (DESIGN.md, "Weeks 3-4: data"):
byte ranges, resumable, Idle priority, paused on battery. Only when the owner
says so (the downloads count against a data limit).

    python tools/human/fetch.py download 2026-10 --limit-mb 200
    python tools/human/fetch.py extract 2026-10 --out NAME --quota-positions 2000000
    python tools/human/fetch.py run 2026-10 --out NAME --quota-positions 2000000 --max-mb 2500
    python tools/human/fetch.py report NAME

download: the first --limit-mb of the compressed file into
  chess-data/human/raw/<file>.part, in --chunk-mb byte ranges (curl --range),
  appending; a rerun continues from the bytes on disk, so nothing is
  downloaded twice. Pauses (checks every minute) while on battery.
extract: zstd -dc the .part | human_extract --out chess-data/human/<NAME>,
  both at Idle priority. A partial file ends mid-game: human_extract keeps
  only complete games and exits 3 (more input needed); it resumes by byte
  offset, so extract can run again after more is downloaded.
run: download a chunk, extract, until human_extract reports every quota
  filled (exit 0) or --max-mb is reached. Never past --max-mb.
report: per band, the games and positions kept and the share of games read
  that passed every filter, and every left-out reason (from state.txt).
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

import psutil

ROOT = Path(__file__).resolve().parents[2]
CHESS_DATA = Path(os.environ.get("PLY_DATA", ROOT.parent / "chess-data"))
HUMAN = CHESS_DATA / "human"
BASE_URL = os.environ.get("PLY_LICHESS_URL", "https://database.lichess.org/standard")
MB = 1_000_000
IDLE_PRIORITY_CLASS = 0x00000040
CREATE_NO_WINDOW = 0x08000000


def file_name(month: str) -> str:
    return f"lichess_db_standard_rated_{month}.pgn.zst"


def part_path(month: str) -> Path:
    return HUMAN / "raw" / (file_name(month) + ".part")


def tool(name: str, env: str) -> str:
    if os.environ.get(env):
        return os.environ[env]
    build = Path(os.environ.get("PLY_BUILD_DIR", ROOT / "build" / "engine"))
    for n in (name + ".exe", name):
        if (build / n).exists():
            return str(build / n)
    found = shutil.which(name) or (shutil.which("zstd", path="C:/msys64/ucrt64/bin") if name == "zstd" else None)
    if not found:
        sys.exit(f"{name} not found (set {env})")
    return found


def idle() -> None:
    psutil.Process().nice(psutil.IDLE_PRIORITY_CLASS if os.name == "nt" else 19)


def on_battery() -> bool:
    b = psutil.sensors_battery()
    return bool(b) and not b.power_plugged


def wait_for_power(say=print, sleep=time.sleep, check=on_battery) -> None:
    paused = False
    while check():
        if not paused:
            say("on battery: download paused (checking every minute)")
            paused = True
        sleep(60)
    if paused:
        say("on mains power: resuming")


def remote_size(url: str) -> int:
    out = subprocess.run(["curl", "-sIL", url], capture_output=True, text=True, check=True).stdout
    sizes = [int(l.split(":", 1)[1]) for l in out.splitlines() if l.lower().startswith("content-length:")]
    if not sizes:
        sys.exit(f"no size for {url}")
    return sizes[-1]


def download(month: str, limit: int, chunk: int, say=print, power=wait_for_power) -> int:
    """Extends the .part to min(limit, file size) bytes. Returns its size."""
    idle()
    url = f"{BASE_URL}/{file_name(month)}"
    part = part_path(month)
    part.parent.mkdir(parents=True, exist_ok=True)
    meta = part.with_suffix(".json")
    info = json.loads(meta.read_text()) if meta.exists() else {"url": url, "size": remote_size(url)}
    meta.write_text(json.dumps(info, indent=2))
    target = min(limit, info["size"])
    have = part.stat().st_size if part.exists() else 0
    while have < target:
        power(say=say)
        end = min(have + chunk, target) - 1
        tmp = part.with_suffix(".chunk")
        t0 = time.time()
        flags = (CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS) if os.name == "nt" else 0
        subprocess.run(["curl", "-sSf", "--retry", "5", "--range", f"{have}-{end}", "-o", str(tmp), url],
                       check=True, creationflags=flags)
        got = tmp.read_bytes()
        if len(got) != end - have + 1:
            sys.exit(f"range {have}-{end}: got {len(got)} bytes (server ignored the range?)")
        with open(part, "ab") as f:
            f.write(got)
        tmp.unlink()
        have += len(got)
        dt = max(time.time() - t0, 1e-3)
        say(f"{have / MB:,.0f} / {target / MB:,.0f} MB ({len(got) / MB / dt:.1f} MB/s)")
    return have


def extract(month: str, out: str, extra: list[str]) -> int:
    """zstd -dc .part | human_extract; returns human_extract's exit code."""
    idle()
    flags = (CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS) if os.name == "nt" else 0
    dest = HUMAN / out
    dest.mkdir(parents=True, exist_ok=True)
    z = subprocess.Popen([tool("zstd", "PLY_ZSTD"), "-dcq", str(part_path(month))], stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, creationflags=flags)
    with open(dest / "extract.log", "a") as log:
        h = subprocess.run([tool("human_extract", "PLY_HUMAN_EXTRACT"), "--out", str(dest), *extra],
                           stdin=z.stdout, stderr=log, creationflags=flags)
    z.stdout.close()
    z.wait()
    return h.returncode


def report(out: str) -> dict:
    st = (HUMAN / out / "state.txt").read_text().splitlines()
    read = next(int(l.split()[1]) for l in st if l.startswith("games_read "))
    rep = {"games_read": read, "offset": next(int(l.split()[1]) for l in st if l.startswith("offset ")),
           "bands": {}, "reasons": {}}
    for l in st:
        f = l.split()
        if f[0] == "reason":
            rep["reasons"][f[1]] = int(f[2])
        elif f[0] == "band":
            games, positions = int(f[4]), int(f[6])
            rep["bands"][f[2]] = {"games": games, "positions": positions,
                                  "pass_rate": round(games / read, 5) if read else None,
                                  "positions_per_game": round(positions / games, 1) if games else None}
    return rep


def main() -> None:
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("download")
    d.add_argument("month")
    d.add_argument("--limit-mb", type=int, required=True)
    d.add_argument("--chunk-mb", type=int, default=50)
    for name in ("extract", "run"):
        e = sub.add_parser(name)
        e.add_argument("month")
        e.add_argument("--out", required=True)
        e.add_argument("--quota-positions", type=int, default=0)
        e.add_argument("--quota-games", type=int, default=0)
        e.add_argument("--extra", nargs=argparse.REMAINDER, default=[])
        if name == "run":
            e.add_argument("--max-mb", type=int, required=True)
            e.add_argument("--chunk-mb", type=int, default=250)
    r = sub.add_parser("report")
    r.add_argument("out")
    a = ap.parse_args()

    if a.cmd == "download":
        download(a.month, a.limit_mb * MB, a.chunk_mb * MB)
    elif a.cmd == "report":
        print(json.dumps(report(a.out), indent=2))
    else:
        quota = ["--quota-positions", str(a.quota_positions), "--quota-games", str(a.quota_games), *a.extra]
        if a.cmd == "extract":
            sys.exit(extract(a.month, a.out, quota))
        have = part_path(a.month).stat().st_size if part_path(a.month).exists() else 0
        while True:
            code = extract(a.month, a.out, quota) if have else 3
            if code != 3:
                print(f"human_extract exit {code}" + (": every quota filled" if code == 0 else ""))
                sys.exit(code)
            if have >= a.max_mb * MB:
                print(f"stopped at --max-mb {a.max_mb}: quotas not filled; ask before downloading more")
                sys.exit(3)
            have = download(a.month, min(have + a.chunk_mb * MB, a.max_mb * MB), a.chunk_mb * MB)


if __name__ == "__main__":
    main()
