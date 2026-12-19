// PlyEngine against the real WASM engine (ply-worker.js in a Node worker
// thread). Needs ply.js / ply.wasm in web/public/engine/, which are build outputs:
// CI runs this right after building them; elsewhere it is skipped unless
// they have been downloaded (gh run download <run> -n ply-wasm -D web/public/engine).
import { afterAll, describe, expect, it } from "vitest";
import { engineBuilt, nodeWorker } from "../test/node-worker";
import { NET_NAME } from "./net";
import { PlyEngine, type Info } from "./ply-engine";

describe.skipIf(!engineBuilt)("PlyEngine with the WASM engine", () => {
    const engine = engineBuilt ? new PlyEngine(nodeWorker()) : (null as unknown as PlyEngine);
    afterAll(() => engine?.quit());

    it("init: id name Ply with the net's tag, Hash 32 / max 32", async () => {
        const id = await engine.init();
        expect(id.name).toBe(`Ply (net ${NET_NAME.slice(4, -5)})`);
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

    it("legalMoves answers during a search, before the bestmove", async () => {
        engine.position("startpos", ["e2e4", "e7e5"]);
        let finished = false;
        const bm = engine.go("infinite", { timeoutMs: 5000 }).then((m) => ((finished = true), m));
        await new Promise((r) => setTimeout(r, 100));
        const lm = await engine.legalMoves(1000);
        expect(finished).toBe(false);
        expect(lm).toMatchObject({ status: "ongoing", check: false });
        expect(lm.fen).toBe("rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2");
        expect(lm.moves).toHaveLength(29);
        engine.stop();
        await bm;
    });
});
