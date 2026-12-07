// Ply's engine worker (Phase 3, DESIGN.md "The engine in WebAssembly, in a
// Web Worker"). Runs the WebAssembly engine off the page's main thread and
// speaks plain UCI text both ways:
//   page -> worker: one UCI command line per message ("go depth 10")
//   worker -> page: one engine output line per message ("bestmove e2e4")
// Commands sent before the engine has loaded are queued and run in order.
// "plytiming on" (handled here, not by the engine) makes the worker follow
// each command with "plytiming <command> <received> <start> <end>": wall-clock
// ms (timeOrigin + now) when the message arrived, and when the engine began
// and finished it, so a page can tell time in the engine from time spent
// waiting (DESIGN.md, Weeks 10-11: the legal-moves timing). Off by default.
// The same file runs in a browser module worker and in a Node worker thread
// (the WASM bench and protocol tests), so the tests exercise this exact code.
import createPly from "./ply.js";

const isNode = typeof process === "object" && !!process.versions?.node;
let post;
let listen;
if (isNode) {
    const { parentPort } = await import("node:worker_threads");
    post = (msg) => parentPort.postMessage(msg);
    listen = (fn) => parentPort.on("message", fn);
} else {
    post = (msg) => self.postMessage(msg);
    listen = (fn) => { self.onmessage = (e) => fn(e.data); };
}

const queue = [];
let engine = null;
let timing = false;
const now = () => performance.timeOrigin + performance.now();

function run(line, received) {
    const start = now();
    engine.ccall("ply_command", "number", ["string"], [String(line)]);
    if (timing) post(`plytiming ${String(line).split(" ", 1)[0]} ${received.toFixed(3)} ${start.toFixed(3)} ${now().toFixed(3)}`);
}

listen((line) => {
    if (line === "plytiming on") {
        timing = true;
        return;
    }
    const received = now();
    if (engine) run(line, received);
    else queue.push([line, received]);
});

engine = await createPly({
    print: (line) => post(line),
    printErr: (line) => post(`info string stderr ${line}`),
});
for (const [line, received] of queue.splice(0)) run(line, received);
