// Typed front end for Ply's engine worker (Phase 3, Weeks 1-2; DESIGN.md
// "The engine in WebAssembly, in a Web Worker").
//
// The worker (ply-worker.js) speaks plain UCI: one command line per message
// in, one output line per message out. This class adds what the app needs
// on top: a listener API, promises for uciok / readyok / bestmove with
// timeouts, and a parser for "info" lines (for the thinking panel).
//
// It talks to the worker through `WorkerLike`, so tests can drive it with a
// fake worker, and Node tests can wrap a worker_threads Worker.

import { isAndroid, NativeWorker } from "@/lib/native";

/** The part of a Web Worker this class uses. */
export interface WorkerLike {
    postMessage(message: string): void;
    addEventListener(type: "message", listener: (event: { data: unknown }) => void): void;
    addEventListener(type: "error", listener: (event: { message?: string }) => void): void;
    terminate(): void;
}

export type Score = { kind: "cp"; value: number } | { kind: "mate"; value: number };

/** One parsed "info" line. Fields the line doesn't carry are absent. */
export interface Info {
    depth?: number;
    seldepth?: number;
    multipv?: number;
    score?: Score;
    /** "lowerbound" / "upperbound" when the score is only a bound. */
    bound?: "lower" | "upper";
    nodes?: number;
    nps?: number;
    timeMs?: number;
    hashfull?: number;
    pv?: string[];
    /** Text after "info string", if that's what the line is. */
    string?: string;
}

export interface BestMove {
    move: string;
    ponder?: string;
}

export interface GoOptions {
    /** Called for each "info" line of this search. */
    onInfo?: (info: Info, line: string) => void;
    /** Reject if no bestmove arrives within this many ms (default: none). */
    timeoutMs?: number;
}

export interface EngineId {
    name: string;
    author: string;
    /** Raw "option name ..." lines, as the engine sent them. */
    options: string[];
}

export type GameStatus = "ongoing" | "checkmate" | "stalemate" | "insufficient" | "repetition" | "fifty";

/**
 * The engine's answer to "legalmoves" (a non-UCI command): the app's only
 * source of chess rules. `moves` is empty unless status is "ongoing".
 */
export interface LegalMoves {
    status: GameStatus;
    check: boolean;
    fen: string;
    moves: string[];
}

export class EngineError extends Error {}

const STATUSES: readonly GameStatus[] = ["ongoing", "checkmate", "stalemate", "insufficient", "repetition", "fifty"];

/**
 * Parses "legalmoves status <s> check <yes|no> fen <6 fields> moves ...";
 * returns null for any other line or a malformed one.
 */
export function parseLegalMoves(line: string): LegalMoves | null {
    const t = line.trim().split(/\s+/);
    if (t[0] !== "legalmoves" || t[1] !== "status" || t[3] !== "check" || t[5] !== "fen" || t[12] !== "moves") {
        return null;
    }
    const status = t[2] as GameStatus;
    if (!STATUSES.includes(status) || (t[4] !== "yes" && t[4] !== "no")) return null;
    const moves = t.slice(13);
    if (!moves.every((m) => /^[a-h][1-8][a-h][1-8][qrbn]?$/.test(m))) return null;
    return { status, check: t[4] === "yes", fen: t.slice(6, 12).join(" "), moves };
}

const INT_FIELDS: Record<string, keyof Info> = {
    depth: "depth",
    seldepth: "seldepth",
    multipv: "multipv",
    nodes: "nodes",
    nps: "nps",
    time: "timeMs",
    hashfull: "hashfull",
};

/** Parses a UCI "info" line; returns null for any other line. */
export function parseInfo(line: string): Info | null {
    const t = line.trim().split(/\s+/);
    if (t[0] !== "info") return null;
    const info: Info = {};
    for (let i = 1; i < t.length; i++) {
        const key = t[i] ?? "";
        if (key === "string") {
            info.string = line.trim().replace(/^info\s+string\s?/, "");
            break;
        }
        if (key === "pv") {
            info.pv = t.slice(i + 1);
            break;
        }
        if (key === "score") {
            const kind = t[i + 1];
            const value = Number(t[i + 2]);
            if ((kind === "cp" || kind === "mate") && Number.isFinite(value)) {
                info.score = { kind, value };
                i += 2;
                if (t[i + 1] === "lowerbound" || t[i + 1] === "upperbound") {
                    info.bound = t[i + 1] === "lowerbound" ? "lower" : "upper";
                    i++;
                }
            }
            continue;
        }
        const field = INT_FIELDS[key];
        if (field !== undefined && i + 1 < t.length) {
            const n = Number(t[i + 1]);
            if (Number.isFinite(n)) (info as Record<string, number>)[field] = n;
            i++;
        }
    }
    return info;
}

/** The engine's answer to "fromsan": the moves it read, and the first one it couldn't, if any. */
export interface FromSanResult {
    uci: string[];
    error: { index: number; kind: "illegal" | "ambiguous"; san: string } | null;
}

/** Parses "fromsan e2e4 ... [error <n> illegal|ambiguous <SAN>]" (n counts from 1; index is 0-based). */
export function parseFromSan(line: string): FromSanResult {
    const t = line.trim().split(/\s+/).slice(1);
    const at = t.indexOf("error");
    if (at < 0) return { uci: t, error: null };
    const kind = t[at + 2] === "ambiguous" ? "ambiguous" : "illegal";
    return { uci: t.slice(0, at), error: { index: Number(t[at + 1]) - 1, kind, san: t.slice(at + 3).join(" ") } };
}

/** Parses "bestmove e2e4 [ponder e7e5]"; returns null for any other line. */
export function parseBestMove(line: string): BestMove | null {
    const t = line.trim().split(/\s+/);
    if (t[0] !== "bestmove" || !t[1]) return null;
    return t[2] === "ponder" && t[3] ? { move: t[1], ponder: t[3] } : { move: t[1] };
}

interface PendingSearch {
    resolve: (bm: BestMove) => void;
    reject: (e: Error) => void;
    onInfo?: GoOptions["onInfo"];
    timer?: ReturnType<typeof setTimeout>;
}

/** A command answered by one reply line starting with its keyword ("legalmoves", "san"). */
interface PendingReply {
    resolve: (line: string) => void;
    reject: (e: Error) => void;
    timer?: ReturnType<typeof setTimeout>;
}

/** Commands whose reply is one line starting with the command's own name. */
const REPLY_KEYWORDS = ["legalmoves", "san", "fromsan"] as const;
type ReplyKeyword = (typeof REPLY_KEYWORDS)[number];

type Waiter = { test: (line: string) => boolean; cancel: (e: Error) => void };

export class PlyEngine {
    private readonly worker: WorkerLike;
    private listeners = new Set<(line: string) => void>();
    private waiters: Waiter[] = [];
    /** One entry per "go" sent; the engine answers each with one bestmove, in order. */
    private searches: PendingSearch[] = [];
    /** Per reply keyword, one entry per command sent, answered in order. */
    private replies = new Map<ReplyKeyword, PendingReply[]>(REPLY_KEYWORDS.map((k) => [k, []]));
    private failure: EngineError | null = null;
    private closed = false;

    constructor(worker: WorkerLike) {
        this.worker = worker;
        worker.addEventListener("message", (event) => this.receive(String(event.data)));
        worker.addEventListener("error", (event) =>
            this.fail(new EngineError(`engine worker error: ${event.message ?? "unknown"}`)),
        );
    }

    /** The error that stopped the engine, if one has. */
    get error(): EngineError | null {
        return this.failure;
    }

    /** True while a "go" is waiting for its bestmove. */
    get searching(): boolean {
        return this.searches.length > 0;
    }

    /** Sends one UCI command line. */
    send(line: string): void {
        if (this.failure) throw this.failure;
        if (this.closed) throw new EngineError("engine is closed");
        if (/[\r\n]/.test(line)) throw new EngineError("one UCI command per send");
        this.worker.postMessage(line);
    }

    /** Calls `fn` for every line from the engine; returns an unsubscribe function. */
    onLine(fn: (line: string) => void): () => void {
        this.listeners.add(fn);
        return () => this.listeners.delete(fn);
    }

    /** Resolves with the next line (from now on) matching `re`. */
    waitFor(re: RegExp, timeoutMs: number, what = String(re)): Promise<string> {
        if (this.failure) return Promise.reject(this.failure);
        return new Promise((resolve, reject) => {
            const waiter: Waiter = {
                test: (line) => {
                    if (!re.test(line)) return false;
                    clearTimeout(timer);
                    resolve(line);
                    return true;
                },
                cancel: (e) => {
                    clearTimeout(timer);
                    reject(e);
                },
            };
            const timer = setTimeout(() => {
                this.waiters = this.waiters.filter((w) => w !== waiter);
                reject(new EngineError(`timeout after ${timeoutMs} ms waiting for ${what}`));
            }, timeoutMs);
            this.waiters.push(waiter);
        });
    }

    /** "uci" -> "uciok". Commands sent before the engine loads are queued by the worker. */
    async init(timeoutMs = 30000): Promise<EngineId> {
        const id: EngineId = { name: "", author: "", options: [] };
        const off = this.onLine((line) => {
            if (line.startsWith("id name ")) id.name = line.slice(8);
            else if (line.startsWith("id author ")) id.author = line.slice(10);
            else if (line.startsWith("option name ")) id.options.push(line);
        });
        try {
            const ok = this.waitFor(/^uciok$/, timeoutMs, "uciok");
            this.send("uci");
            await ok;
        } finally {
            off();
        }
        return id;
    }

    /** "isready" -> "readyok". */
    async isReady(timeoutMs = 10000): Promise<void> {
        const ok = this.waitFor(/^readyok$/, timeoutMs, "readyok");
        this.send("isready");
        await ok;
    }

    setOption(name: string, value: string | number): void {
        this.send(`setoption name ${name} value ${value}`);
    }

    newGame(): void {
        this.send("ucinewgame");
    }

    /** "position startpos|fen <fen> [moves ...]". */
    position(fen: "startpos" | string, moves: readonly string[] = []): void {
        const base = fen === "startpos" ? "position startpos" : `position fen ${fen}`;
        this.send(moves.length ? `${base} moves ${moves.join(" ")}` : base);
    }

    /**
     * The legal moves and game status for the engine's current position
     * (the last "position" sent). Answers during a search too.
     */
    // 15 s, not 5: the engine answers in milliseconds, but a slow device's
    // page can be busy for seconds as Play opens (the emulator: 2.8 s between
    // uciok and the page acting on it; once over 5 s, "Engine error").
    async legalMoves(timeoutMs = 15000): Promise<LegalMoves> {
        const line = await this.request("legalmoves", "legalmoves", timeoutMs);
        const parsed = parseLegalMoves(line);
        if (!parsed) throw new EngineError(`bad legalmoves line: ${line}`);
        return parsed;
    }

    /**
     * The moves `uci` (played in order from the engine's current position)
     * in standard algebraic notation, from the engine ("san", non-UCI).
     * Stops at the first illegal move, so the result may be shorter.
     * Answers during a search too.
     */
    async san(uci: readonly string[], timeoutMs = 5000): Promise<string[]> {
        const line = await this.request(uci.length ? `san ${uci.join(" ")}` : "san", "san", timeoutMs);
        return line.trim().split(/\s+/).slice(1);
    }

    /**
     * SAN as written in a PGN, played from the engine's current position, as
     * UCI ("fromsan", non-UCI). The engine reads the SAN leniently (0-0,
     * "e8Q", annotation marks, over-specified or "x"-less moves) and stops
     * at the first move it can't read, saying why.
     */
    async fromSan(san: readonly string[], timeoutMs = 10000): Promise<FromSanResult> {
        const line = await this.request(san.length ? `fromsan ${san.join(" ")}` : "fromsan", "fromsan", timeoutMs);
        return parseFromSan(line);
    }

    /** Sends `command` and resolves with its reply line; replies come back in the order asked. */
    private request(command: string, keyword: ReplyKeyword, timeoutMs: number): Promise<string> {
        if (this.failure) return Promise.reject(this.failure);
        const queue = this.replies.get(keyword)!;
        return new Promise((resolve, reject) => {
            const pending: PendingReply = { resolve, reject };
            pending.timer = setTimeout(() => {
                this.fail(new EngineError(`timeout after ${timeoutMs} ms waiting for ${keyword}`));
            }, timeoutMs);
            queue.push(pending);
            try {
                this.send(command);
            } catch (e) {
                queue.splice(queue.indexOf(pending), 1);
                clearTimeout(pending.timer);
                reject(e as Error);
            }
        });
    }

    /**
     * Sends "go <params>" (e.g. "depth 10", "movetime 1000", "infinite") and
     * resolves with its bestmove. A "go" sent while another search runs stops
     * that one first (the engine answers it with its own bestmove), so each
     * promise gets the bestmove of its own search.
     */
    go(params: string, options: GoOptions = {}): Promise<BestMove> {
        if (this.failure) return Promise.reject(this.failure);
        return new Promise((resolve, reject) => {
            const search: PendingSearch = { resolve, reject, onInfo: options.onInfo };
            if (options.timeoutMs !== undefined) {
                search.timer = setTimeout(() => {
                    this.fail(new EngineError(`timeout after ${options.timeoutMs} ms waiting for bestmove`));
                }, options.timeoutMs);
            }
            this.searches.push(search);
            try {
                this.send(params ? `go ${params}` : "go");
            } catch (e) {
                this.searches = this.searches.filter((s) => s !== search);
                if (search.timer) clearTimeout(search.timer);
                reject(e as Error);
            }
        });
    }

    /** Asks the running search to stop; its go() promise resolves with the bestmove. */
    stop(): void {
        this.send("stop");
    }

    /** Sends "quit" and terminates the worker; pending promises reject. */
    quit(): void {
        if (this.closed) return;
        if (!this.failure) {
            try {
                this.worker.postMessage("quit");
            } catch {
                // the worker is going away regardless
            }
        }
        this.worker.terminate();
        this.closed = true;
        this.rejectAll(new EngineError("engine was closed"));
    }

    private receive(line: string): void {
        if (line.startsWith("info ")) {
            const info = parseInfo(line);
            const current = this.searches[0];
            if (info && current?.onInfo) current.onInfo(info, line);
        } else if (this.replies.has(line.split(" ", 1)[0] as ReplyKeyword)) {
            const pending = this.replies.get(line.split(" ", 1)[0] as ReplyKeyword)!.shift();
            if (pending) {
                clearTimeout(pending.timer);
                pending.resolve(line);
            }
        } else if (line.startsWith("bestmove")) {
            const bm = parseBestMove(line);
            const search = this.searches.shift();
            if (search) {
                if (search.timer) clearTimeout(search.timer);
                if (bm) search.resolve(bm);
                else search.reject(new EngineError(`bad bestmove line: ${line}`));
            }
        }
        for (const fn of [...this.listeners]) fn(line);
        this.waiters = this.waiters.filter((w) => !w.test(line));
    }

    private fail(error: EngineError): void {
        if (this.failure || this.closed) return;
        this.failure = error;
        this.rejectAll(error);
    }

    private rejectAll(error: Error): void {
        for (const s of this.searches.splice(0)) {
            if (s.timer) clearTimeout(s.timer);
            s.reject(error);
        }
        for (const queue of this.replies.values()) {
            for (const r of queue.splice(0)) {
                clearTimeout(r.timer);
                r.reject(error);
            }
        }
        for (const w of this.waiters.splice(0)) w.cancel(error);
    }
}

/**
 * The eval the website plays with. ply.wasm has the net (DESIGN.md, "The net
 * on the website", step 3), but the website stays classic until step 4
 * makes NNUE its default. The Android app uses the engine's own default (nnue).
 */
export const WEB_EVAL: "classic" | "nnue" = "classic";

/** Starts the engine: in a browser module worker, or in the Android app through its bridge (lib/native.ts). */
export function createPlyEngine(
    workerUrl: string | URL = "/engine/ply-worker.js",
): PlyEngine {
    if (isAndroid()) return new PlyEngine(new NativeWorker());
    const engine = new PlyEngine(new Worker(workerUrl, { type: "module" }));
    // Queued by the worker until the engine has loaded; runs before "uci".
    engine.setOption("Eval", WEB_EVAL);
    return engine;
}
