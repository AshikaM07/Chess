// PlyEngine against the real WASM engine (ply-worker.js in a Node worker
// thread). Needs ply.js / ply.wasm in web/public/engine/, which are build outputs:
// CI runs this right after building them; elsewhere it is skipped unless
// they have been downloaded (gh run download <run> -n ply-wasm -D web/public/engine).
import { existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { Worker } from "node:worker_threads";
import { afterAll, describe, expect, it } from "vitest";
import { PlyEngine, type Info, type WorkerLike } from "./ply-engine";

const workerPath = fileURLToPath(new URL("../public/engine/ply-worker.js", import.meta.url));
const built = existsSync(fileURLToPath(new URL("../public/engine/ply.wasm", import.meta.url)));
// CI sets PLY_REQUIRE_WASM=1 so a missing build fails instead of skipping.
if (!built && process.env.PLY_REQUIRE_WASM === "1") throw new Error("PLY_REQUIRE_WASM=1 but web/public/engine/ply.wasm is missing");

/** A worker_threads Worker behind the browser Worker interface. */
function nodeWorker(path: string): WorkerLike {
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

describe.skipIf(!built)("PlyEngine with the WASM engine", () => {
    const engine = built ? new PlyEngine(nodeWorker(workerPath)) : (null as unknown as PlyEngine);
    afterAll(() => engine?.quit());

    it("init: id name Ply, Hash 32 / max 32", async () => {
        const id = await engine.init();
        expect(id.name).toBe("Ply");
        expect(id.options.find((o) => o.startsWith("option name Hash"))).toMatch(/default 32 min 1 max 32$/);
        await engine.isReady();
    });

    it("go depth 8 gives a legal-looking bestmove and parsed info", async () => {
        const infos: Info[] = [];
        engine.newGame();
        engine.position("startpos", ["e2e4", "e7e5", "g1f3"]);
        const bm = await engine.go("depth 8", { onInfo: (i) => infos.push(i), timeoutMs: 30000 });
        expect(bm.move).toMatch(/^[a-h][1-8][a-h][1-8][qrbn]?$/);
        const last = infos.filter((i) => i.depth !== undefined).at(-1);
        expect(last?.depth).toBe(8);
        expect(last?.score).toBeDefined();
        expect(last?.pv?.[0]).toBe(bm.move);
    });

    it("promotion: a7a8q", async () => {
        engine.position("4k3/P7/8/8/8/8/8/4K3 w - - 0 1");
        await expect(engine.go("depth 6", { timeoutMs: 10000 })).resolves.toMatchObject({ move: "a7a8q" });
    });

    it("go infinite -> stop, 20 times; go during a search", async () => {
        for (let i = 0; i < 20; i++) {
            engine.position("startpos");
            const bm = engine.go("infinite", { timeoutMs: 5000 });
            await new Promise((r) => setTimeout(r, 20 + (i % 5) * 30));
            engine.stop();
            await bm;
        }
        const first = engine.go("infinite", { timeoutMs: 5000 });
        await new Promise((r) => setTimeout(r, 50));
        const second = engine.go("movetime 200", { timeoutMs: 5000 });
        await expect(first).resolves.toHaveProperty("move");
        await expect(second).resolves.toHaveProperty("move");
        expect(engine.searching).toBe(false);
    });
});
