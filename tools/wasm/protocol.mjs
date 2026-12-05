// UCI protocol and threads check for the WASM engine (Phase 3, Weeks 1-2),
// including the day-1 deadlock spike: the search thread's output is proxied
// to the worker's main thread, which blocks in `stop` while joining the
// search. Every wait has a timeout, so a deadlock fails the check instead of
// hanging it.
//
//   node tools/wasm/protocol.mjs [stop_cycles]
import { Engine } from "./harness.mjs";

const cycles = Number(process.argv[2] ?? 50);
const engine = new Engine();
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let step = "";

async function check(name, fn) {
    step = name;
    const t0 = Date.now();
    await fn();
    console.log(`ok  ${name} (${Date.now() - t0} ms)`);
}

try {
    // Sent before the module has loaded: must be queued, not lost.
    await check("queued before load: uci -> uciok", async () => {
        const p = engine.waitFor(/^uciok$/, 30000, "uciok");
        engine.send("uci");
        await p;
    });
    await check("isready -> readyok", async () => {
        const p = engine.waitFor(/^readyok$/, 5000, "readyok");
        engine.send("isready");
        await p;
    });
    await check("Hash option is 32 / max 32", async () => {
        const line = engine.lines.find((l) => l.startsWith("option name Hash"));
        if (!/default 32 min 1 max 32$/.test(line ?? "")) throw new Error(`got: ${line}`);
    });
    await check("position + go depth 8 -> legal bestmove", async () => {
        const p = engine.waitFor(/^bestmove /, 30000, "bestmove");
        engine.send("ucinewgame");
        engine.send("position startpos moves e2e4 e7e5 g1f3");
        engine.send("go depth 8");
        const bm = await p;
        if (!/^bestmove [a-h][1-8][a-h][1-8][qrbn]?$/.test(bm)) throw new Error(bm);
    });
    await check("go movetime 300 -> bestmove within 2 s", async () => {
        const p = engine.waitFor(/^bestmove /, 2000, "bestmove");
        engine.send("position startpos");
        engine.send("go movetime 300");
        await p;
    });
    await check("go wtime 1000 winc 10 -> bestmove within 2 s", async () => {
        const p = engine.waitFor(/^bestmove /, 2000, "bestmove");
        engine.send("go wtime 1000 btime 1000 winc 10 binc 10");
        await p;
    });
    await check("promotion: bestmove a7a8q", async () => {
        const p = engine.waitFor(/^bestmove /, 5000, "bestmove");
        engine.send("position fen 4k3/P7/8/8/8/8/8/4K3 w - - 0 1");
        engine.send("go depth 6");
        const bm = await p;
        if (bm !== "bestmove a7a8q") throw new Error(bm);
    });
    await check(`deadlock spike: go infinite -> stop, ${cycles} times`, async () => {
        for (let i = 0; i < cycles; i++) {
            const p = engine.waitFor(/^bestmove /, 3000, `bestmove after stop (cycle ${i + 1})`);
            engine.send("position startpos");
            engine.send("go infinite");
            await sleep(20 + (i % 5) * 40);  // stop at different points in the search
            engine.send("stop");
            await p;
        }
    });
    await check("info lines arrive while searching (not only at the end)", async () => {
        const first = engine.waitFor(/^info depth /, 3000, "info during search");
        const p = engine.waitFor(/^bestmove /, 5000, "bestmove");
        engine.send("go infinite");
        await first;
        engine.send("stop");
        await p;
    });
    await check("go while a search runs: the old one stops, one bestmove each", async () => {
        const before = engine.lines.filter((l) => l.startsWith("bestmove")).length;
        const p = engine.waitFor(/^bestmove /, 3000, "first bestmove");
        engine.send("go infinite");
        await sleep(100);
        engine.send("go movetime 200");
        await p;
        await engine.waitFor(/^bestmove /, 3000, "second bestmove");
        const after = engine.lines.filter((l) => l.startsWith("bestmove")).length;
        if (after - before !== 2) throw new Error(`${after - before} bestmoves`);
    });
    await check("isready during a search -> readyok", async () => {
        const r = engine.waitFor(/^readyok$/, 1000, "readyok");
        const p = engine.waitFor(/^bestmove /, 3000, "bestmove");
        engine.send("go infinite");
        await sleep(50);
        engine.send("isready");
        await r;
        engine.send("stop");
        await p;
    });
    await check("quit during a search returns", async () => {
        engine.send("go infinite");
        await sleep(100);
        await engine.close();
    });
    console.log("PROTOCOL OK");
    process.exit(0);
} catch (e) {
    console.error(`FAIL at "${step}": ${e.message}`);
    console.error("last lines:", engine.lines.slice(-8));
    process.exit(1);
}
