"""Lichess monthly PGN downloads for Phase 5 (DESIGN.md, "Weeks 3-4: data"):
byte ranges, resumable, Idle priority, paused on battery. Only when the owner
says so (the downloads count against a data limit).

    python tools/human/fetch.py download 2026-10 --limit-mb 200
    python tools/human/fetch.py extract 2026-10 --out NAME --quota-positions 2000000
    python tools/human/fetch.py run 2026-10 --out NAME --quota-positions 2000000 --max-mb 2500
    python tools/human/fetch.py report NAME
    python tools/human/fetch.py sample 2026-10 --out NAME --slices 160 --seed 1 --quota-positions 2000000
    python tools/human/fetch.py leakage NAME_A NAME_B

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
sample: frames from across the whole month instead of its first hours.
  Lichess's .pgn.zst is a run of independent zstd frames (about 4.7 MB
  compressed, 32 MiB of PGN each), each after a 12-byte skippable frame that
  holds its size (pzstd's layout). The file is cut into --slices equal byte
  slices; in each, a start byte is drawn at random (--seed and the month fix
  the draw), and the first --frames-per-slice frames from there are taken.
  Slices are processed in a shuffled order (same seed), so quotas that fill
  early still leave a sample spread over the month. Frames are kept on disk
  (raw/frames/MONTH/), one file each, so a rerun downloads nothing twice;
  the plan, the seed, every frame's offset, size, sha256 and first game's
  UTC date and time are in NAME/sample.json. Each frame's partial first and
  last games are cut off before human_extract reads it.
leakage: the Lichess game ids two outputs share (must be none: no game in
  both the training and the test month). Exit 1 if any.

All downloads use curl -4: Lichess over this laptop's IPv6 route measured
29-55 KB/s, over IPv4 0.43-2.0 MB/s (LOG.md, 2026-12-28). Only fetch.py's
own curl calls are affected; no system setting changes.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import random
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
CURL = ["curl", "-4"]  # IPv4 only (see the docstring)
# pzstd's skippable frame before every zstd frame: magic 0x184D2A50, payload
# length 4, then the next frame's compressed size; then the zstd frame magic.
SKIP_MARK = bytes.fromhex("502a4d1804000000")
ZSTD_MAGIC = bytes.fromhex("28b52ffd")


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
    out = subprocess.run([*CURL, "-sIL", url], capture_output=True, text=True, check=True).stdout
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
        subprocess.run([*CURL, "-sSf", "--retry", "5", "--range", f"{have}-{end}", "-o", str(tmp), url],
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


def _flags() -> int:
    return (CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS) if os.name == "nt" else 0


def plan_sample(month: str, size: int, slices: int, per_slice: int, seed: int) -> dict:
    """The draw: one random start byte in each of `slices` equal slices, and a
    shuffled processing order, both from (seed, month) alone."""
    if slices <= 0 or per_slice <= 0 or size < slices:
        sys.exit("bad --slices / --frames-per-slice")
    rng = random.Random(f"{seed}:{month}")
    width = size // slices
    starts = [i * width + rng.randrange(width) for i in range(slices)]
    order = list(range(slices))
    rng.shuffle(order)
    return {"month": month, "size": size, "seed": seed, "slices": slices, "frames_per_slice": per_slice,
            "starts": starts, "order": order, "runs": {}}


def _frames_in(buf: bytes, pos: int):
    """(offset, size) of the complete marked frames in buf from pos on, in order,
    and the offset where the next one would start."""
    out = []
    while pos + 16 <= len(buf) and buf[pos:pos + 8] == SKIP_MARK and buf[pos + 12:pos + 16] == ZSTD_MAGIC:
        n = int.from_bytes(buf[pos + 8:pos + 12], "little")
        if pos + 12 + n > len(buf):
            break
        out.append((pos + 12, n))
        pos += 12 + n
    return out, pos


def locate_frames(url: str, start: int, count: int, chunk: int = 1 << 16, tries: int = 5, sleep=time.sleep):
    """Streams the file from `start` until the first marked frame and then
    `count` complete frames (or the end of the file) are in hand; returns
    [(absolute offset, bytes)]. curl is stopped as soon as they are; the
    bytes before the first marker (the end of an earlier frame) are dropped.
    A stream that ends because curl FAILED (not the end of the file) is
    retried `tries` times, then raises: the slice is never recorded short
    (LOG.md, 2026-12-29: one slice was, before this check)."""
    for attempt in range(1, tries + 1):
        got, ok = _locate_once(url, start, count, chunk)
        if ok:
            return got
        if attempt < tries:
            sleep(10 * attempt)
    raise RuntimeError(f"download from byte {start} failed {tries} times; rerun to resume")


def _locate_once(url: str, start: int, count: int, chunk: int):
    """(frames, ok): ok is False if curl failed before the stream was done."""
    stopped = False
    p = subprocess.Popen([*CURL, "-sSf", "--retry", "5", "--range", f"{start}-", url], stdout=subprocess.PIPE,
                         creationflags=_flags())
    buf = bytearray()
    first, scan = -1, 0
    try:
        while True:
            data = p.stdout.read(chunk)
            buf += data
            while first < 0:
                i = buf.find(SKIP_MARK, scan)
                if i < 0:
                    scan = max(scan, len(buf) - len(SKIP_MARK))
                    break
                if i + 16 > len(buf):
                    scan = i  # check it once more bytes are in
                    break
                if buf[i + 12:i + 16] == ZSTD_MAGIC:
                    first = i
                else:
                    scan = i + 1
            if first >= 0:
                frames, _ = _frames_in(buf, first)
                if len(frames) >= count:
                    stopped = True  # we stop curl: not a failure
                    break
                if not data:
                    break
            elif not data:
                frames = []
                break
    finally:
        if p.poll() is None:
            p.kill()
        p.stdout.close()
        p.wait()
    ok = stopped or p.returncode == 0
    return [(start + off, bytes(buf[off:off + n])) for off, n in frames[:count]], ok


def fetch_exact(url: str, offset: int, size: int) -> bytes:
    r = subprocess.run([*CURL, "-sSf", "--retry", "5", "--range", f"{offset}-{offset + size - 1}", url],
                       capture_output=True, check=True, creationflags=_flags())
    if len(r.stdout) != size:
        sys.exit(f"range at {offset}: got {len(r.stdout)} bytes, wanted {size}")
    return r.stdout


def decode_frame(frame: bytes) -> bytes:
    r = subprocess.run([tool("zstd", "PLY_ZSTD"), "-dcq"], input=frame, capture_output=True, check=True,
                       creationflags=_flags())
    return r.stdout


def whole_games(text: bytes) -> bytes:
    """A frame's PGN without its first and last games, either of which may be
    cut by the frame's edges (the last one is dropped even when complete:
    its end can't be told apart from a cut)."""
    start = 0 if text.startswith(b"[Event ") else text.find(b"\n[Event ") + 1
    end = text.rfind(b"\n[Event ") + 1
    return text[start:end] if 0 < end and start < end else b""


def _header(text: bytes, name: bytes):
    i = text.find(b"[" + name + b' "')
    if i < 0:
        return None
    j = text.find(b'"]', i)
    return text[i + len(name) + 3:j].decode()


def _save_json(path: Path, data: dict) -> None:
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(data, indent=1))
    os.replace(tmp, path)


def sample(month: str, out: str, slices: int, per_slice: int, seed: int, extra: list[str], say=print,
           power=wait_for_power) -> int:
    """Downloads the planned frames slice by slice (in the plan's order) and
    feeds their whole games to one human_extract, which stops at its quotas.
    Returns human_extract's exit code (0: quotas filled; 3: every planned
    frame read first)."""
    idle()
    url = f"{BASE_URL}/{file_name(month)}"
    dest = HUMAN / out
    dest.mkdir(parents=True, exist_ok=True)
    plan_path = dest / "sample.json"
    frames_dir = HUMAN / "raw" / "frames" / month
    frames_dir.mkdir(parents=True, exist_ok=True)
    if plan_path.exists():
        plan = json.loads(plan_path.read_text())
        if (plan["month"], plan["seed"], plan["slices"], plan["frames_per_slice"]) != (month, seed, slices, per_slice):
            sys.exit(f"{plan_path} has another plan (month {plan['month']}, seed {plan['seed']}, slices "
                     f"{plan['slices']}, frames per slice {plan['frames_per_slice']}): refused")
    else:
        plan = plan_sample(month, remote_size(url), slices, per_slice, seed)
        plan["url"] = url
        _save_json(plan_path, plan)

    h = subprocess.Popen([tool("human_extract", "PLY_HUMAN_EXTRACT"), "--out", str(dest), *extra],
                         stdin=subprocess.PIPE, stderr=open(dest / "extract.log", "a"), creationflags=_flags())
    seen = set()
    try:
        for s in plan["order"]:
            if h.poll() is not None:
                break
            run = plan["runs"].get(str(s), {"frames": [], "complete": False})
            if not run["complete"]:
                power(say=say)
                frames = run["frames"]
                if not frames:
                    found = locate_frames(url, plan["starts"][s], per_slice)
                else:  # resume a run part way: the next frame's offset is known
                    found = []
                    off = frames[-1]["offset"] + frames[-1]["size"]
                    while len(frames) + len(found) < per_slice and off + 16 <= plan["size"]:
                        head = fetch_exact(url, off, 12)
                        if head[:8] != SKIP_MARK:
                            sys.exit(f"no frame marker at {off}")
                        n = int.from_bytes(head[8:12], "little")
                        found.append((off + 12, fetch_exact(url, off + 12, n)))
                        off += 12 + n
                for off, data in found:
                    path = frames_dir / f"{off}.zst"
                    tmp = path.with_suffix(".tmp")
                    tmp.write_bytes(data)
                    os.replace(tmp, path)
                    text = decode_frame(data)
                    frames.append({"offset": off, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                                   "utc_date": _header(text, b"UTCDate"), "utc_time": _header(text, b"UTCTime")})
                    plan["runs"][str(s)] = run
                    _save_json(plan_path, plan)
                # Fewer than asked only at the end of the file.
                run["complete"] = True
                plan["runs"][str(s)] = run
                _save_json(plan_path, plan)
                first = frames[0] if frames else None
                say(f"slice {s}: {len(frames)} frame(s)" +
                    (f" at {first['offset']} ({first['utc_date']} {first['utc_time']})" if first else ""))
            for fr in run["frames"]:
                if fr["offset"] in seen:  # two slices reached the same frame: read once
                    continue
                seen.add(fr["offset"])
                data = (frames_dir / f"{fr['offset']}.zst").read_bytes()
                if hashlib.sha256(data).hexdigest() != fr["sha256"]:
                    sys.exit(f"frame {fr['offset']}: sha256 differs from sample.json")
                try:
                    h.stdin.write(whole_games(decode_frame(data)))
                    h.stdin.flush()
                except (BrokenPipeError, OSError):
                    break  # human_extract stopped (its quotas filled)
    finally:
        # Always end human_extract's input (it checkpoints at game
        # boundaries), or an exception here would leave it waiting forever.
        try:
            h.stdin.close()
        except OSError:
            pass
        code = h.wait()
    return code


def game_ids(out: str) -> set:
    ids = set()
    for p in (HUMAN / out).rglob("shard_*.bin"):
        data = p.read_bytes()
        for i in range(0, len(data) - 63, 64):
            ids.add(data[i + 52:i + 60])
    return ids


def leakage(a: str, b: str) -> dict:
    ia, ib = game_ids(a), game_ids(b)
    shared = ia & ib
    return {"games_a": len(ia), "games_b": len(ib), "shared": len(shared),
            "examples": sorted(x.decode(errors="replace") for x in shared)[:10]}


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
    sm = sub.add_parser("sample")
    sm.add_argument("month")
    sm.add_argument("--out", required=True)
    sm.add_argument("--slices", type=int, required=True)
    sm.add_argument("--frames-per-slice", type=int, default=1)
    sm.add_argument("--seed", type=int, required=True)
    sm.add_argument("--quota-positions", type=int, default=0)
    sm.add_argument("--quota-games", type=int, default=0)
    sm.add_argument("--extra", nargs=argparse.REMAINDER, default=[])
    lk = sub.add_parser("leakage")
    lk.add_argument("a")
    lk.add_argument("b")
    a = ap.parse_args()

    if a.cmd == "sample":
        quota = ["--quota-positions", str(a.quota_positions), "--quota-games", str(a.quota_games), *a.extra]
        code = sample(a.month, a.out, a.slices, a.frames_per_slice, a.seed, quota)
        print(f"human_extract exit {code}" + (": every quota filled" if code == 0 else
                                               ": every planned frame read, quotas not filled" if code == 3 else ""))
        sys.exit(code)
    if a.cmd == "leakage":
        rep = leakage(a.a, a.b)
        print(json.dumps(rep, indent=2))
        sys.exit(1 if rep["shared"] else 0)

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
