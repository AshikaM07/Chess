// Ply's engine worker (Phase 3, DESIGN.md "The engine in WebAssembly, in a
// Web Worker"). Runs the WebAssembly engine off the page's main thread and
// speaks plain UCI text both ways:
//   page -> worker: one UCI command line per message ("go depth 10")
//   worker -> page: one engine output line per message ("bestmove e2e4")
// Commands sent before the engine has loaded are queued and run in order.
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

function run(line) {
    engine.ccall("ply_command", "number", ["string"], [String(line)]);
}

listen((line) => {
    if (engine) run(line);
    else queue.push(line);
});

engine = await createPly({
    print: (line) => post(line),
    printErr: (line) => post(`info string stderr ${line}`),
});
for (const line of queue.splice(0)) run(line);
