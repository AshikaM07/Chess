// Unit tests for PlyEngine with a fake worker: no WASM needed.
import { afterEach, describe, expect, it, vi } from "vitest";
import { EngineError, PlyEngine, WEB_EVAL, createPlyEngine, parseBestMove, parseFromSan, parseInfo, parseLegalMoves, type WorkerLike } from "./ply-engine";

class FakeWorker implements WorkerLike {
    sent: string[] = [];
    terminated = false;
    private onMessage: ((e: { data: unknown }) => void)[] = [];
    private onError: ((e: { message?: string }) => void)[] = [];

    postMessage(message: string): void {
        this.sent.push(message);
    }
    addEventListener(type: "message" | "error", listener: (e: never) => void): void {
        if (type === "message") this.onMessage.push(listener as (e: { data: unknown }) => void);
        else this.onError.push(listener as (e: { message?: string }) => void);
    }
    terminate(): void {
        this.terminated = true;
    }
    /** The engine prints a line. */
    emit(...lines: string[]): void {
        for (const line of lines) for (const fn of this.onMessage) fn({ data: line });
    }
    crash(message: string): void {
        for (const fn of this.onError) fn({ message });
    }
}

const setup = () => {
    const worker = new FakeWorker();
    return { worker, engine: new PlyEngine(worker) };
};

afterEach(() => {
    vi.useRealTimers();
});

describe("parseInfo", () => {
    it("parses a full search line", () => {
        expect(
            parseInfo("info depth 12 seldepth 18 score cp 34 nodes 123456 nps 789000 hashfull 12 time 156 pv e2e4 e7e5 g1f3"),
        ).toEqual({
            depth: 12,
            seldepth: 18,
            score: { kind: "cp", value: 34 },
            nodes: 123456,
            nps: 789000,
            hashfull: 12,
            timeMs: 156,
            pv: ["e2e4", "e7e5", "g1f3"],
        });
    });
    it("parses mate scores, negative scores and bounds", () => {
        expect(parseInfo("info depth 9 score mate -3 pv a1a2")?.score).toEqual({ kind: "mate", value: -3 });
        const bound = parseInfo("info depth 7 score cp -15 lowerbound nodes 10");
        expect(bound).toMatchObject({ score: { kind: "cp", value: -15 }, bound: "lower", nodes: 10 });
    });
    it("keeps info string text whole", () => {
        expect(parseInfo("info string stderr depth 3 is odd")).toEqual({ string: "stderr depth 3 is odd" });
    });
    it("returns null for other lines", () => {
        expect(parseInfo("bestmove e2e4")).toBeNull();
        expect(parseInfo("")).toBeNull();
    });
});

describe("parseBestMove", () => {
    it("parses with and without ponder", () => {
        expect(parseBestMove("bestmove e7e8q")).toEqual({ move: "e7e8q" });
        expect(parseBestMove("bestmove e2e4 ponder e7e5")).toEqual({ move: "e2e4", ponder: "e7e5" });
        expect(parseBestMove("info depth 1")).toBeNull();
        expect(parseBestMove("bestmove")).toBeNull();
    });
});

describe("parseLegalMoves", () => {
    const fen = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1";
    it("parses an ongoing position", () => {
        expect(parseLegalMoves(`legalmoves status ongoing check no fen ${fen} moves a7a6 e7e5 g8f6`)).toEqual({
            status: "ongoing",
            check: false,
            fen,
            moves: ["a7a6", "e7e5", "g8f6"],
        });
    });
    it("parses a finished game (no moves) and promotions", () => {
        expect(parseLegalMoves(`legalmoves status checkmate check yes fen ${fen} moves`)).toMatchObject({
            status: "checkmate",
            check: true,
            moves: [],
        });
        expect(parseLegalMoves(`legalmoves status ongoing check no fen ${fen} moves a7a8q a7a8n`)?.moves).toEqual([
            "a7a8q",
            "a7a8n",
        ]);
    });
    it("rejects other or malformed lines", () => {
        expect(parseLegalMoves("bestmove e2e4")).toBeNull();
        expect(parseLegalMoves(`legalmoves status won check no fen ${fen} moves`)).toBeNull();
        expect(parseLegalMoves(`legalmoves status ongoing check maybe fen ${fen} moves`)).toBeNull();
        expect(parseLegalMoves("legalmoves status ongoing check no fen 8/8/8 w - - moves")).toBeNull();
        expect(parseLegalMoves(`legalmoves status ongoing check no fen ${fen} moves e2e9`)).toBeNull();
    });
});

describe("parseFromSan", () => {
    it("reads the moves, and the first error with a 0-based index", () => {
        expect(parseFromSan("fromsan e2e4 e7e5")).toEqual({ uci: ["e2e4", "e7e5"], error: null });
        expect(parseFromSan("fromsan")).toEqual({ uci: [], error: null });
        expect(parseFromSan("fromsan e2e4 e7e5 error 3 illegal Nf9")).toEqual({
            uci: ["e2e4", "e7e5"],
            error: { index: 2, kind: "illegal", san: "Nf9" },
        });
        expect(parseFromSan("fromsan error 1 ambiguous Nd2").error).toEqual({ index: 0, kind: "ambiguous", san: "Nd2" });
    });
});

describe("PlyEngine", () => {
    it("init sends uci and collects id and options until uciok", async () => {
        const { worker, engine } = setup();
        const id = engine.init();
        expect(worker.sent).toEqual(["uci"]);
        worker.emit("id name Ply", "id author someone", "option name Hash type spin default 32 min 1 max 32", "uciok");
        await expect(id).resolves.toEqual({
            name: "Ply",
            author: "someone",
            options: ["option name Hash type spin default 32 min 1 max 32"],
        });
    });

    it("isReady resolves on readyok", async () => {
        const { worker, engine } = setup();
        const r = engine.isReady();
        expect(worker.sent).toEqual(["isready"]);
        worker.emit("readyok");
        await expect(r).resolves.toBeUndefined();
    });

    it("builds position, setoption and ucinewgame commands", () => {
        const { worker, engine } = setup();
        engine.newGame();
        engine.setOption("Hash", 16);
        engine.position("startpos");
        engine.position("startpos", ["e2e4", "e7e5"]);
        engine.position("4k3/P7/8/8/8/8/8/4K3 w - - 0 1", ["a7a8q"]);
        expect(worker.sent).toEqual([
            "ucinewgame",
            "setoption name Hash value 16",
            "position startpos",
            "position startpos moves e2e4 e7e5",
            "position fen 4k3/P7/8/8/8/8/8/4K3 w - - 0 1 moves a7a8q",
        ]);
    });

    it("refuses a line with a newline in it (one command per message)", () => {
        const { engine } = setup();
        expect(() => engine.send("stop\ngo")).toThrow(EngineError);
    });

    it("go resolves with its bestmove and passes info lines to onInfo", async () => {
        const { worker, engine } = setup();
        const infos: number[] = [];
        const bm = engine.go("depth 2", { onInfo: (info) => infos.push(info.depth ?? -1) });
        expect(worker.sent).toEqual(["go depth 2"]);
        expect(engine.searching).toBe(true);
        worker.emit("info depth 1 score cp 10 pv e2e4", "info depth 2 score cp 20 pv d2d4", "bestmove d2d4 ponder d7d5");
        await expect(bm).resolves.toEqual({ move: "d2d4", ponder: "d7d5" });
        expect(infos).toEqual([1, 2]);
        expect(engine.searching).toBe(false);
    });

    it("a go during a search: each promise gets its own bestmove, in order", async () => {
        const { worker, engine } = setup();
        const first = engine.go("infinite");
        const second = engine.go("movetime 200");
        worker.emit("bestmove e2e4");  // the engine stops the first search
        worker.emit("bestmove d2d4");
        await expect(first).resolves.toEqual({ move: "e2e4" });
        await expect(second).resolves.toEqual({ move: "d2d4" });
    });

    it("stop sends stop; the go promise resolves with the bestmove", async () => {
        const { worker, engine } = setup();
        const bm = engine.go("infinite");
        engine.stop();
        expect(worker.sent).toEqual(["go infinite", "stop"]);
        worker.emit("bestmove g1f3");
        await expect(bm).resolves.toEqual({ move: "g1f3" });
    });

    it("legalMoves sends legalmoves and parses the reply", async () => {
        const { worker, engine } = setup();
        const lm = engine.legalMoves();
        expect(worker.sent).toEqual(["legalmoves"]);
        worker.emit("info depth 3", "legalmoves status stalemate check no fen 7k/5Q2/6K1/8/8/8/8/8 b - - 0 1 moves");
        await expect(lm).resolves.toEqual({
            status: "stalemate",
            check: false,
            fen: "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1",
            moves: [],
        });
    });

    it("two legalMoves in flight each get their own answer, in order", async () => {
        const { worker, engine } = setup();
        const first = engine.legalMoves();
        const second = engine.legalMoves();
        worker.emit("legalmoves status ongoing check no fen 8/8/8/8/8/8/8/K6k w - - 0 1 moves a1a2");
        worker.emit("legalmoves status stalemate check no fen 8/8/8/8/8/8/8/K6k b - - 0 1 moves");
        expect((await first).moves).toEqual(["a1a2"]);
        expect((await second).status).toBe("stalemate");
    });

    it("san sends the moves and returns the SAN list; replies queue per command", async () => {
        const { worker, engine } = setup();
        const a = engine.san(["g1f3", "b8c6"]);
        const lm = engine.legalMoves();
        const b = engine.san([]);
        expect(worker.sent).toEqual(["san g1f3 b8c6", "legalmoves", "san"]);
        worker.emit("san Nf3 Nc6", "legalmoves status ongoing check no fen 8/8/8/8/8/8/8/K6k w - - 0 1 moves a1a2", "san");
        await expect(a).resolves.toEqual(["Nf3", "Nc6"]);
        await expect(lm).resolves.toMatchObject({ moves: ["a1a2"] });
        await expect(b).resolves.toEqual([]);
    });

    it("legalMoves rejects a malformed reply", async () => {
        const { worker, engine } = setup();
        const lm = engine.legalMoves();
        worker.emit("legalmoves status ongoing check no");
        await expect(lm).rejects.toThrow("bad legalmoves line");
    });

    it("onLine sees every line until unsubscribed", () => {
        const { worker, engine } = setup();
        const seen: string[] = [];
        const off = engine.onLine((l) => seen.push(l));
        worker.emit("info depth 1", "readyok");
        off();
        worker.emit("uciok");
        expect(seen).toEqual(["info depth 1", "readyok"]);
    });

    it("waitFor times out", async () => {
        vi.useFakeTimers();
        const { engine } = setup();
        const p = engine.waitFor(/^readyok$/, 1000, "readyok");
        vi.advanceTimersByTime(1001);
        await expect(p).rejects.toThrow("timeout after 1000 ms waiting for readyok");
    });

    it("a go timeout fails the engine: the search and later calls reject", async () => {
        vi.useFakeTimers();
        const { engine } = setup();
        const bm = engine.go("depth 30", { timeoutMs: 500 });
        vi.advanceTimersByTime(501);
        await expect(bm).rejects.toThrow("waiting for bestmove");
        expect(engine.error).toBeInstanceOf(EngineError);
        expect(() => engine.send("isready")).toThrow(EngineError);
    });

    it("a worker error rejects everything pending", async () => {
        const { worker, engine } = setup();
        const bm = engine.go("infinite");
        const ready = engine.waitFor(/^readyok$/, 10000);
        worker.crash("Aborted(OOM)");
        await expect(bm).rejects.toThrow("engine worker error: Aborted(OOM)");
        await expect(ready).rejects.toThrow("Aborted(OOM)");
        await expect(engine.go("depth 1")).rejects.toThrow("Aborted(OOM)");
    });

    it("quit sends quit, terminates the worker and rejects a pending search", async () => {
        const { worker, engine } = setup();
        const bm = engine.go("infinite");
        engine.quit();
        expect(worker.sent).toEqual(["go infinite", "quit"]);
        expect(worker.terminated).toBe(true);
        await expect(bm).rejects.toThrow("engine was closed");
        expect(() => engine.send("uci")).toThrow("engine is closed");
    });
});

describe("createPlyEngine (the website)", () => {
    afterEach(() => vi.unstubAllGlobals());

    // ply.wasm has the net, whose own default is nnue: the website sets its eval first.
    it("sets the website's eval before anything else", () => {
        const sent: string[] = [];
        vi.stubGlobal(
            "Worker",
            class {
                postMessage(m: string) {
                    sent.push(m);
                }
                addEventListener() {}
                terminate() {}
            },
        );
        createPlyEngine();
        expect(WEB_EVAL).toBe("classic");  // until step 4 (DESIGN.md, "The net on the website")
        expect(sent[0]).toBe(`setoption name Eval value ${WEB_EVAL}`);
    });
});
