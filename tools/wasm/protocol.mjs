// UCI protocol and threads check for the WASM engine (Phase 3, Weeks 1-2),
// including the day-1 deadlock spike: the search thread's output is proxied
// to the worker's main thread, which blocks in `stop` while joining the
// search. Every wait has a timeout, so a deadlock fails the check instead of
// hanging it.
//
//   node tools/wasm/protocol.mjs [stop_cycles] [stress_cycles] [bench_nodes]
import { Engine } from "./harness.mjs";

const cycles = Number(process.argv[2] ?? 50);
const stressCycles = Number(process.argv[3] ?? 60);
const BENCH = Number(process.argv[4] ?? 289924);  // CI passes the native bench
const engine = new Engine();
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let step = "";
// Resolves once `n` more lines matching `re` have arrived than there were
// when it was called (a waitFor per line would miss one that arrives early).
const waitCount = (re, n, ms, what) => new Promise((resolve, reject) => {
    const start = engine.lines.filter((l) => re.test(l)).length;
    const t0 = Date.now();
    const poll = setInterval(() => {
        if (engine.lines.filter((l) => re.test(l)).length - start >= n) { clearInterval(poll); resolve(); }
        else if (Date.now() - t0 > ms) { clearInterval(poll); reject(new Error(`timeout after ${ms} ms waiting for ${what}`)); }
    }, 5);
});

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
    // The web app's rules (non-UCI "legalmoves"): answered on the worker's
    // thread while the search runs on its pthread, before the bestmove.
    await check("legalmoves during a search: answered before the bestmove", async () => {
        engine.send("position startpos moves e2e4 e7e5");
        let finished = false;
        const p = engine.waitFor(/^bestmove /, 5000, "bestmove").then(() => { finished = true; });
        engine.send("go infinite");
        await sleep(100);
        const t0 = Date.now();
        const lm = engine.waitFor(/^legalmoves /, 1000, "legalmoves");
        engine.send("legalmoves");
        const line = await lm;
        const ms = Date.now() - t0;
        if (finished) throw new Error("the search finished before legalmoves was answered");
        const want = "legalmoves status ongoing check no fen rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2 moves ";
        if (!line.startsWith(want) || line.slice(want.length).split(" ").length !== 29) throw new Error(line);
        console.log(`    legalmoves answered in ${ms} ms during the search`);
        engine.send("stop");
        await p;
    });
    await check("san during a search: answered before the bestmove", async () => {
        engine.send("position startpos moves e2e4 e7e5");
        let finished = false;
        const p = engine.waitFor(/^bestmove /, 5000, "bestmove").then(() => { finished = true; });
        engine.send("go infinite");
        await sleep(100);
        const t0 = Date.now();
        const reply = engine.waitFor(/^san( |$)/, 1000, "san");
        engine.send("san g1f3 b8c6 f1b5 a7a6 b5c6 d7c6 e1g1");
        const line = await reply;
        const ms = Date.now() - t0;
        if (finished) throw new Error("the search finished before san was answered");
        if (line !== "san Nf3 Nc6 Bb5 a6 Bxc6 dxc6 O-O") throw new Error(line);
        console.log(`    san answered in ${ms} ms during the search`);
        engine.send("stop");
        await p;
    });
    // The web app asks for SAN and legal moves while Ply searches. Every reply
    // must come back whole and separate: once, a reply written while the
    // search thread was still putting an info line together landed inside
    // that line, so the page lost it (a move's SAN, or Ply's bestmove).
    await check("no interleaved lines: san and legalmoves fired into 10 searches", async () => {
        engine.send("position startpos moves e2e4 e7e5");
        const first = engine.lines.length;
        const ROUNDS = 10, PER = 30;
        for (let round = 0; round < ROUNDS; round++) {
            const bm = waitCount(/^bestmove /, 1, 10000, "bestmove");
            engine.send("go movetime 150");
            for (let i = 0; i < PER; i++) {
                engine.send(i % 2 ? "legalmoves" : "san g1f3 b8c6 f1b5");
                await sleep(3);
            }
            await bm;
        }
        await sleep(300);
        const lines = engine.lines.slice(first);
        const legal = "legalmoves status ongoing check no fen rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2 moves ";
        const INFO = /^info (depth \d+ score (cp|mate) -?\d+ nodes \d+ time \d+ hashfull \d+ pv( [a-h][1-8][a-h][1-8][qrbn]?)+|string tt probes \d+( \w+ \d+)+)$/;
        const bad = lines.filter((l) => !(l === "san Nf3 Nc6 Bb5" || l.startsWith(legal) || /^bestmove [a-h][1-8][a-h][1-8][qrbn]?$/.test(l) || INFO.test(l)));
        const sans = lines.filter((l) => l === "san Nf3 Nc6 Bb5").length;
        const legals = lines.filter((l) => l.startsWith(legal)).length;
        const bests = lines.filter((l) => l.startsWith("bestmove ")).length;
        if (bad.length || sans !== (ROUNDS * PER) / 2 || legals !== (ROUNDS * PER) / 2 || bests !== ROUNDS)
            throw new Error(`san ${sans}/${(ROUNDS * PER) / 2}, legalmoves ${legals}/${(ROUNDS * PER) / 2}, bestmove ${bests}/${ROUNDS}; malformed lines:\n${bad.slice(0, 5).join("\n")}`);
        console.log(`    ${sans} san, ${legals} legalmoves, ${bests} bestmove: all whole`);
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
    // The heap is a fixed 128 MiB with no growth: a reallocation that
    // fragments it aborts the worker (Aborted(OOM), LOG.md 2026-12-06), and
    // the harness then exits with code 2. Hash changes, ucinewgame,
    // searches stopped at different points, commands fired while a search
    // runs, and bench (which must still count the native number even when
    // sent during a search).
    await check(`memory stress: ${stressCycles} cycles of Hash changes, ucinewgame, searches, bench`, async () => {
        const sizes = [32, 1, 16, 32, 8, 2, 32, 4];
        for (let i = 0; i < stressCycles; i++) {
            engine.send(`setoption name Hash value ${sizes[i % sizes.length]}`);
            engine.send("ucinewgame");
            engine.send("position startpos moves e2e4 c7c5");
            if (i % 10 === 9) {
                engine.send("go infinite");
                await sleep(20);
                const n = engine.waitFor(/^Nodes searched/, 60000, `bench (cycle ${i + 1})`);
                engine.send("bench");  // must stop the search first
                const nodes = Number((await n).split(":")[1]);
                if (nodes !== BENCH) throw new Error(`bench during a search: ${nodes} nodes, expected ${BENCH}`);
                continue;
            }
            // Two searches, two bestmoves: the second "go" stops the first.
            const p = waitCount(/^bestmove /, 2, 5000, `2 bestmoves (cycle ${i + 1})`);
            engine.send("go infinite");
            await sleep(10 + (i % 4) * 25);
            engine.send("position startpos");  // a burst while the search runs
            engine.send("go infinite");
            engine.send("stop");
            await p;
        }
        const r = engine.waitFor(/^readyok$/, 5000, "readyok after the stress");
        engine.send("isready");
        await r;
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
