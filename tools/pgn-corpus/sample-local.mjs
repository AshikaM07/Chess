// Samples the PGN test corpus's own games (DESIGN.md, Weeks 8-9): a seeded
// uniform random sample over every game in the fastchess and gauntlet PGNs
// under chess-data/ (engine games with comments like {+0.35/12 0.21s} and
// FEN starts from opening books). Only the sample is committed.
//
//   node tools/pgn-corpus/sample-local.mjs [count] [seed]   (defaults: 200, 20261206)
import { createReadStream, readdirSync, statSync, writeFileSync } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { gameSplitter, reservoir, rng } from "./sample.mjs";

const [count = "200", seed = "20261206"] = process.argv.slice(2);
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const data = path.resolve(root, "../chess-data");
const files = [];
const walk = (dir) => {
    for (const name of readdirSync(dir).sort()) {
        const p = path.join(dir, name);
        if (statSync(p).isDirectory()) {
            if (name !== "lichess") walk(p);
        } else if (name.endsWith(".pgn")) files.push(p);
    }
};
walk(data);

const sample = reservoir(Number(count), rng(Number(seed)));
for (const f of files) {
    const split = gameSplitter((g) => sample.add(g));
    const s = createReadStream(f, { encoding: "utf8" });
    for await (const chunk of s) split.push(chunk);
    split.end();
}
const out = path.join(root, "web/test/pgn-corpus/own-games-sample.pgn");
writeFileSync(out, sample.items.join("\n"));
console.log(`${sample.items.length} of ${sample.seen} games from ${files.length} files -> ${path.relative(root, out)}`);
