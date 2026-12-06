// Drives web/public/engine/ply-worker.js from Node, the way the page will: the
// engine runs in a worker thread and this side only sends and receives UCI
// lines, so a deadlock inside the engine can't stop the watchdog timers here.
import { Worker } from "node:worker_threads";
import { fileURLToPath } from "node:url";
import path from "node:path";

const here = path.dirname(fileURLToPath(import.meta.url));
export const WORKER = path.resolve(here, "../../web/public/engine/ply-worker.js");

export class Engine {
    constructor(workerPath = WORKER) {
        this.lines = [];
        this.waiters = [];
        this.worker = new Worker(workerPath);
        this.worker.on("message", (line) => {
            this.lines.push(line);
            if (process.env.PLY_ECHO) console.log("<", line);
            this.waiters = this.waiters.filter((w) => !w.test(line));
        });
        this.worker.on("error", (e) => { console.error("worker error:", e); process.exit(2); });
    }

    send(line) {
        if (process.env.PLY_ECHO) console.log(">", line);
        this.worker.postMessage(line);
    }

    // Resolves with the first line (from now on) matching `re`; rejects
    // after `ms` -- a hang or deadlock shows up here as a timeout.
    waitFor(re, ms, what = String(re)) {
        return new Promise((resolve, reject) => {
            const timer = setTimeout(() => reject(new Error(`timeout after ${ms} ms waiting for ${what}`)), ms);
            this.waiters.push({
                test: (line) => {
                    if (!re.test(line)) return false;
                    clearTimeout(timer);
                    resolve(line);
                    return true;
                },
            });
        });
    }

    async close() {
        this.send("quit");
        await new Promise((r) => setTimeout(r, 100));
        await this.worker.terminate();
    }
}
