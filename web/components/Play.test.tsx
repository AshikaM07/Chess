// @vitest-environment jsdom
// The play loop against a scripted fake engine: what the page sends, and
// how it reacts to legalmoves answers and bestmoves.
import { act, cleanup, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, beforeAll, describe, expect, it } from "vitest";
import { START_FEN } from "@/lib/game";
import { PlyEngine, type WorkerLike } from "@/lib/ply-engine";
import Play from "./Play";

type Answer = { status?: string; check?: boolean; fen: string; moves: string[] };

/** A fake engine worker: answers legalmoves from `positions` (keyed by the last "position" line); searches wait for release(). */
class ScriptedWorker implements WorkerLike {
    sent: string[] = [];
    private onMessage: ((e: { data: unknown }) => void)[] = [];
    private position = "position startpos";
    private searching = false;
    constructor(private positions: Record<string, Answer & { best?: string }>) {}

    postMessage(line: string): void {
        this.sent.push(line);
        if (line === "uci") this.emit("id name Ply", "uciok");
        else if (line.startsWith("position")) this.position = line;
        else if (line === "legalmoves") {
            const a = this.positions[this.position];
            if (!a) throw new Error(`no script for ${this.position}`);
            const status = a.status ?? "ongoing";
            this.emit(`legalmoves status ${status} check ${a.check ? "yes" : "no"} fen ${a.fen} moves ${status === "ongoing" ? a.moves.join(" ") : ""}`.trimEnd());
        } else if (line.startsWith("go")) this.searching = true;
        else if (line === "stop" && this.searching) this.release();
    }
    addEventListener(type: "message" | "error", fn: (e: never) => void): void {
        if (type === "message") this.onMessage.push(fn as (e: { data: unknown }) => void);
    }
    terminate(): void {}
    /** Ends the running search with the scripted bestmove for the current position. */
    release(): void {
        if (!this.searching) throw new Error("no search running");
        this.searching = false;
        this.emit(`bestmove ${this.positions[this.position]?.best ?? "0000"}`);
    }
    get isSearching(): boolean {
        return this.searching;
    }
    private emit(...lines: string[]): void {
        // Asynchronous, like a real worker.
        queueMicrotask(() => lines.forEach((l) => this.onMessage.forEach((fn) => fn({ data: l }))));
    }
}

const AFTER_E4 = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1";
const AFTER_E4_E5 = "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2";
const START_MOVES = ["e2e4", "d2d4", "g1f3"];

const script = (extra: Record<string, Answer & { best?: string }> = {}) => ({
    "position startpos": { fen: START_FEN, moves: START_MOVES, best: "e2e4" },
    "position startpos moves e2e4": { fen: AFTER_E4, moves: ["e7e5", "c7c5"], best: "e7e5" },
    "position startpos moves e2e4 e7e5": { fen: AFTER_E4_E5, moves: ["g1f3", "f1c4"] },
    ...extra,
});

function setup(positions = script()) {
    const worker = new ScriptedWorker(positions);
    const createEngine = () => new PlyEngine(worker);
    const view = render(<Play createEngine={createEngine} />);
    const sq = (s: string) => view.container.querySelector<HTMLElement>(`[data-square="${s}"]`)!;
    return { worker, sq, ...view };
}

/** Lets queued engine replies and React updates run. */
const settle = () => act(async () => {
    for (let i = 0; i < 10; i++) await Promise.resolve();
});

beforeAll(() => {
    Object.defineProperty(window, "crossOriginIsolated", { value: true, configurable: true });
});
afterEach(cleanup);

describe("Play", () => {
    it("loads the engine, asks for the start position's moves, and waits for the human", async () => {
        const { worker } = setup();
        await settle();
        expect(worker.sent).toEqual(["uci", "position startpos", "legalmoves"]);
        expect(screen.getByRole("status").textContent).toBe("Your move.");
    });

    it("a human move: position + legalmoves, then Ply searches and its bestmove is played", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        expect(worker.sent.slice(3)).toEqual(["position startpos moves e2e4", "legalmoves", "go movetime 1000"]);
        expect(screen.getByRole("status").textContent).toBe("Ply is thinking…");
        expect(sq("e4").querySelector('[data-piece^="w"]')).not.toBeNull();
        expect(sq("e2").getAttribute("aria-label")).toBe("e2, empty, last move");
        await act(async () => worker.release());
        await settle();
        expect(worker.sent.slice(6)).toEqual(["position startpos moves e2e4 e7e5", "legalmoves"]);
        expect(sq("e5").querySelector('[data-piece^="b"]')).not.toBeNull();
        expect(screen.getByRole("status").textContent).toBe("Your move.");
    });

    it("the board takes no moves while Ply thinks", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await userEvent.click(sq("d2"));
        expect(sq("d2").classList).not.toContain("selected");
        expect(worker.isSearching).toBe(true);
    });

    it("game end comes from the engine's status", async () => {
        const { sq } = setup(script({ "position startpos moves e2e4": { status: "checkmate", check: true, fen: AFTER_E4, moves: [] } }));
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        expect(screen.getByRole("status").textContent).toBe("You win by checkmate (1-0).");
        expect(screen.getByRole("button", { name: "Resign" })).toHaveProperty("disabled", true);
    });

    it("undo while Ply thinks: stops the search, drops its bestmove, goes back", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await userEvent.click(screen.getByRole("button", { name: "Undo" }));
        await settle();
        expect(worker.sent.slice(6)).toEqual(["stop", "position startpos", "legalmoves"]);
        expect(sq("e2").querySelector('[data-piece^="w"]')).not.toBeNull();
        expect(sq("e5").querySelector("[data-piece]")).toBeNull();  // the late bestmove e7e5 was dropped
        expect(screen.getByRole("status").textContent).toBe("Your move.");
    });

    it("new game as black: Ply moves first, the board turns round", async () => {
        const { worker, sq, container } = setup();
        await settle();
        await userEvent.selectOptions(screen.getByLabelText(/You play/), "black");
        await userEvent.click(screen.getByRole("button", { name: "Start" }));
        await settle();
        expect(container.querySelector("[data-orientation]")?.getAttribute("data-orientation")).toBe("black");
        expect(worker.sent.slice(-1)).toEqual(["go movetime 1000"]);
        await act(async () => worker.release());
        await settle();
        expect(sq("e4").querySelector('[data-piece^="w"]')).not.toBeNull();
        expect(screen.getByRole("status").textContent).toBe("Your move.");
    });

    it("the time per move setting is used for Ply's searches", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.selectOptions(screen.getByLabelText(/Ply thinks/), "2000");
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        expect(worker.sent.at(-1)).toBe("go movetime 2000");
    });

    it("resign ends the game", async () => {
        setup();
        await settle();
        await userEvent.click(screen.getByRole("button", { name: "Resign" }));
        expect(screen.getByRole("status").textContent).toBe("Ply wins by resignation (0-1).");
    });

    it("says so when the page isn't cross-origin isolated", async () => {
        Object.defineProperty(window, "crossOriginIsolated", { value: false, configurable: true });
        try {
            const { worker } = setup();
            await settle();
            expect(worker.sent).toEqual([]);
            expect(screen.getByRole("status").textContent).toMatch(/isn't cross-origin isolated/);
        } finally {
            Object.defineProperty(window, "crossOriginIsolated", { value: true, configurable: true });
        }
    });
});
