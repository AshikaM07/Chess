// Test helpers for running the real WASM engine (public/engine/) in Node.
import { existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { Worker } from "node:worker_threads";
import type { WorkerLike } from "../lib/ply-engine";

export const WORKER_PATH = fileURLToPath(new URL("../public/engine/ply-worker.js", import.meta.url));

/** True if ply.js / ply.wasm are present (CI builds them; locally: npm run engine:fetch). */
export const engineBuilt = existsSync(fileURLToPath(new URL("../public/engine/ply.wasm", import.meta.url)));

// CI sets PLY_REQUIRE_WASM=1 so a missing build fails instead of skipping.
if (!engineBuilt && process.env.PLY_REQUIRE_WASM === "1") {
    throw new Error("PLY_REQUIRE_WASM=1 but public/engine/ply.wasm is missing");
}

/** A worker_threads Worker behind the browser Worker interface. */
export function nodeWorker(path: string = WORKER_PATH): WorkerLike {
    const w = new Worker(path);
    return {
        postMessage: (m) => w.postMessage(m),
        addEventListener: (type: "message" | "error", fn: (e: never) => void) => {
            if (type === "message") w.on("message", (data) => (fn as (e: { data: unknown }) => void)({ data }));
            else w.on("error", (err) => (fn as (e: { message?: string }) => void)({ message: err.message }));
        },
        terminate: () => void w.terminate(),
    };
}
