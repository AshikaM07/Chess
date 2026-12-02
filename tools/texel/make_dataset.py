"""Week 15 Texel tuning, step 1: the dataset (DESIGN.md, "Texel tuning").

Quiet positions from our own 10+0.1 games on the 500-position book, labelled
with the game result, split by BOOK OPENING (train / validation never share
an opening). Runs at Idle priority on one thread. Resumable: each PGN's
candidates and their extracted terms are cached under <data>/stage1/, so a
rerun skips files already done.

    python tools/texel/make_dataset.py [settings.json]

Writes <data>/<name>/train.txt and val.txt, one position per line:
    <label> <phase> <static> <idx>:<coef> ... | <fen> | <game>
and <name>/summary.json with the counts.
"""
import json, os, random, re, subprocess, sys
from collections import defaultdict

import chess.pgn
import psutil

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
psutil.Process().nice(psutil.IDLE_PRIORITY_CLASS)  # children inherit it

settings_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "tools", "texel", "dataset_settings.json")
S = json.load(open(settings_path))
DATA = S["data_dir"]
STAGE = os.path.join(DATA, "stage1")
OUT = os.path.join(DATA, S["name"])
os.makedirs(STAGE, exist_ok=True)
os.makedirs(OUT, exist_ok=True)
EXTRACT = os.path.join(ROOT, "build", "engine", "texel_extract.exe")

def key4(fen):
    return " ".join(fen.split()[:4])

book = [key4(l.split(" id ")[0].strip().rstrip(";")) for l in open(os.path.join(ROOT, S["book"])) if l.strip()]
assert len(book) == 500 and len(set(book)) == 500, (len(book), len(set(book)))
opening_of = {b: i for i, b in enumerate(book)}
rng = random.Random(S["seed"])
val_openings = set(rng.sample(range(500), S["val_openings"]))

MATE = re.compile(r"^[+-]?M\d+")

def candidates(pgn_path, seen):
    """Positions after the skipped plies, not in check, with game metadata."""
    out = []
    games = kept = 0
    with open(pgn_path, encoding="utf-8", errors="replace") as fh:
        while True:
            game = chess.pgn.read_game(fh)
            if game is None:
                break
            games += 1
            h = game.headers
            fen = h.get("FEN")
            if h.get("TimeControl") != S["time_control"] or not fen or key4(fen) not in opening_of:
                continue
            if h.get("Termination", "normal") != "normal" or h.get("Result") not in ("1-0", "0-1", "1/2-1/2"):
                continue
            gkey = (fen, h.get("GameStartTime"), h.get("White"), h.get("Black"), h.get("Round"))
            if gkey in seen:
                continue
            seen.add(gkey)
            kept += 1
            label = {"1-0": 1.0, "0-1": 0.0, "1/2-1/2": 0.5}[h["Result"]]
            gid = f"{os.path.basename(pgn_path)}#{kept}"
            board = game.board()
            ply = 0
            for node in game.mainline():
                # `node.comment` is the search score of the side to move in
                # `board`, which is the position before node.move.
                if ply >= S["skip_plies"] and not board.is_check():
                    mate = bool(MATE.match(node.comment.strip()))
                    out.append((board.fen(), label, opening_of[key4(fen)], gid, mate))
                board.push(node.move)
                ply += 1
    return games, kept, out

def run():
    files = sorted(f for f in os.listdir(os.path.join(DATA, "pgn")) if f.endswith(".pgn"))
    seen = set()
    per_file = {}
    for f in files:
        cache = os.path.join(STAGE, f + ".tsv")
        meta = os.path.join(STAGE, f + ".json")
        if os.path.exists(meta):  # resume: written last, so its presence means the file is complete
            m = json.load(open(meta))
            seen.update(tuple(k) for k in m["keys"])
            per_file[f] = m
            print(f"{f}: cached ({m['kept']} games)", flush=True)
            continue
        before = set(seen)
        games, kept, cand = candidates(os.path.join(DATA, "pgn", f), seen)
        if cand:
            r = subprocess.run([EXTRACT], input="\n".join(c[0] for c in cand) + "\n",
                               capture_output=True, text=True)
            if r.returncode != 0:
                sys.exit(f"{f}: texel_extract failed: {r.stderr}")
            rows = r.stdout.splitlines()
            assert len(rows) == len(cand), (f, len(rows), len(cand))
        else:
            rows = []
        with open(cache + ".tmp", "w") as w:
            for (fen, label, op, gid, mate), row in zip(cand, rows):
                w.write(f"{label}\t{op}\t{gid}\t{int(mate)}\t{fen}\t{row}\n")
        os.replace(cache + ".tmp", cache)
        m = {"games": games, "kept": kept, "candidates": len(cand), "keys": [list(k) for k in seen - before]}
        json.dump(m, open(meta, "w"))
        per_file[f] = m
        print(f"{f}: {games} games, {kept} kept, {len(cand)} candidates", flush=True)

    # Quiet filter, then sample up to per_game positions from each game.
    by_game = defaultdict(list)
    drop = defaultdict(int)
    for f in files:
        for line in open(os.path.join(STAGE, f + ".tsv")):
            label, op, gid, mate, fen, row = line.rstrip("\n").split("\t")
            parts = row.split()
            check, stat, q, phase = int(parts[0]), int(parts[1]), int(parts[2]), int(parts[3])
            if check:
                drop["in check"] += 1; continue
            if int(mate) or abs(q) >= S["mate_bound"]:
                drop["mate score"] += 1; continue
            if q != stat:
                drop["not quiet (qsearch != static)"] += 1; continue
            if abs(stat) > S["max_abs_eval"]:
                drop["|eval| > %d" % S["max_abs_eval"]] += 1; continue
            by_game[gid].append((label, op, phase, stat, " ".join(parts[4:]), fen, gid))
    rng = random.Random(S["seed"] + 1)
    quiet = sum(len(v) for v in by_game.values())
    # The smallest per-game cap that reaches the target (capped at per_game_max).
    cap = 1
    while cap < S["per_game_max"] and sum(min(len(v), cap) for v in by_game.values()) < S["target_positions"]:
        cap += 1
    train, val = [], []
    for gid in sorted(by_game):
        rows = by_game[gid]
        pick = rng.sample(rows, min(cap, len(rows)))
        (val if int(rows[0][1]) in val_openings else train).extend(pick)
    rng.shuffle(train)
    rng.shuffle(val)
    for name, rows in (("train", train), ("val", val)):
        with open(os.path.join(OUT, name + ".txt"), "w") as w:
            for label, op, phase, stat, feats, fen, gid in rows:
                w.write(f"{label} {phase} {stat} {feats} | {fen} | {gid}\n")
    opening_counts = defaultdict(int)
    for r in train + val:
        opening_counts[int(r[1])] += 1
    summary = {
        "settings": S,
        "games_kept": len(by_game),
        "games_by_file": {f: per_file[f]["kept"] for f in files},
        "candidates": sum(per_file[f]["candidates"] for f in files),
        "dropped": dict(drop),
        "quiet": quiet,
        "per_game_cap": cap,
        "train_positions": len(train),
        "val_positions": len(val),
        "train_games": len({r[6] for r in train}),
        "val_games": len({r[6] for r in val}),
        "openings_used": len(opening_counts),
        "val_openings": sorted(val_openings),
        "openings_in_both": len({int(r[1]) for r in train} & {int(r[1]) for r in val}),
    }
    json.dump(summary, open(os.path.join(OUT, "summary.json"), "w"), indent=2)
    print(json.dumps({k: v for k, v in summary.items() if k not in ("settings", "games_by_file", "val_openings")}, indent=2))

run()
