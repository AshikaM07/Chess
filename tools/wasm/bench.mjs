// WASM bench check (Phase 3, Weeks 1-2): the WebAssembly engine's `bench`
// must search exactly the native node count.
//
//   node tools/wasm/bench.mjs <expected_nodes> [runs] [eval]
//
// Runs `bench` `runs` times (default 5) through web/public/engine/ply-worker.js,
// fails (exit 1) unless every run's "Nodes searched" equals <expected_nodes>,
// and prints the median nodes/second.
import { Engine } from "./harness.mjs";

const expected = Number(process.argv[2]);
const runs = Number(process.argv[3] ?? 5);
// "classic" or "nnue": set with the Eval option first; omitted, the engine's default.
const evalName = process.argv[4];
if (!Number.isInteger(expected) || expected <= 0) {
    console.error("usage: node tools/wasm/bench.mjs <expected_nodes> [runs]");
    process.exit(64);
}

const engine = new Engine();
engine.send("uci");
const id = await engine.waitFor(/^id name /, 30000, "id name");
await engine.waitFor(/^uciok$/, 5000, "uciok");
if (evalName) engine.send(`setoption name Eval value ${evalName}`);

const nps = [];
let ok = true;
for (let i = 0; i < runs; i++) {
    const nodesP = engine.waitFor(/^Nodes searched\s*:/, 120000, "bench result");
    const npsP = engine.waitFor(/^Nodes\/second\s*:/, 120000, "bench nps");
    engine.send("bench");
    const nodes = Number((await nodesP).split(":")[1].trim());
    const n = Number((await npsP).split(":")[1].trim());
    nps.push(n);
    const match = nodes === expected;
    ok &&= match;
    console.log(`run ${i + 1}: ${nodes} nodes (${match ? "matches" : `EXPECTED ${expected}`}), ${n} nps`);
}
nps.sort((a, b) => a - b);
console.log(`${id}${evalName ? ` (Eval ${evalName})` : ""}; median ${nps[Math.floor(nps.length / 2)]} nps over ${runs} runs`);
console.log(ok ? `WASM bench = native bench: ${expected}` : "WASM BENCH MISMATCH");
await engine.close();
process.exit(ok ? 0 : 1);
