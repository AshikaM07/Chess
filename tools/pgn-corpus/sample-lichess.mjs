// Samples the PGN test corpus's Lichess games (DESIGN.md, Weeks 8-9).
//
//   node tools/pgn-corpus/sample-lichess.mjs [month] [count] [seed]
//   (defaults: 2013-01, 2000, 20261206)
//
// Downloads the month from the Lichess open database (CC0,
// https://database.lichess.org/) into chess-data/lichess/ unless it is
// already there, streams it through zstd (Node's own zlib), and writes a
// seeded uniform random sample (reservoir sampling over every game of the
// month) to web/test/pgn-corpus/lichess-<month>-sample.pgn. Only the
// sample is committed; the download stays in chess-data.
import { createWriteStream, existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { pipeline } from "node:stream/promises";
import { Readable } from "node:stream";
import zlib from "node:zlib";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { gameSplitter, reservoir, rng } from "./sample.mjs";

const [month = "2013-01", count = "2000", seed = "20261206"] = process.argv.slice(2);
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const dataDir = path.resolve(root, "../chess-data/lichess");
const file = path.join(dataDir, `lichess_db_standard_rated_${month}.pgn.zst`);
const url = `https://database.lichess.org/standard/lichess_db_standard_rated_${month}.pgn.zst`;

if (!existsSync(file)) {
    mkdirSync(dataDir, { recursive: true });
    console.log(`downloading ${url}`);
    const res = await fetch(url);
    if (!res.ok) throw new Error(`${res.status} ${res.statusText}`);
    await pipeline(Readable.fromWeb(res.body), createWriteStream(file));
}

// The Lichess files are written by pzstd: every zstd frame comes after a
// skippable frame (magic 0x184D2A5?) whose 4-byte payload is that frame's
// compressed size. Node's streaming decoder stops at the first skippable
// frame, so walk the frames here and decompress each one on its own.
function* zstdFrames(buf) {
    let pos = 0;
    while (pos < buf.length) {
        const magic = buf.readUInt32LE(pos);
        if ((magic & 0xfffffff0) === 0x184d2a50) {
            const size = buf.readUInt32LE(pos + 4);
            const next = size === 4 ? buf.readUInt32LE(pos + 8) : 0;
            pos += 8 + size;
            if (next) {
                yield buf.subarray(pos, pos + next);
                pos += next;
            }
        } else {
            yield buf.subarray(pos);  // a plain zstd stream: the rest in one go
            return;
        }
    }
}

const sample = reservoir(Number(count), rng(Number(seed)));
const split = gameSplitter((g) => sample.add(g));
for (const frame of zstdFrames(readFileSync(file))) split.push(zlib.zstdDecompressSync(frame).toString("utf8"));
split.end();

const out = path.join(root, `web/test/pgn-corpus/lichess-${month}-sample.pgn`);
writeFileSync(out, sample.items.join("\n"));
console.log(`${sample.items.length} of ${sample.seen} games -> ${path.relative(root, out)}`);
