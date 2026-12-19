// @vitest-environment jsdom
import "fake-indexeddb/auto";
import { IDBFactory } from "fake-indexeddb";
// The play loop against a scripted fake engine: what the page sends, and
// how it reacts to legalmoves answers and bestmoves.
import { act, cleanup, render, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { renderToString } from "react-dom/server";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { START_FEN } from "@/lib/game";
import { PlyEngine, type WorkerLike } from "@/lib/ply-engine";
import { deleteGame, listGames, resetStoreForTests } from "@/lib/store";
import { loadCurrent, requestNewGame, type NewGameRequest } from "@/lib/session";
import { DEFAULT_SETTINGS } from "@/lib/strength";
import { resetNativeForTests, type NativePort } from "@/lib/native";

// Play navigates with Next's router (New -> Home); record where it goes.
const pushed: string[] = [];
vi.mock("next/navigation", () => ({ useRouter: () => ({ push: (href: string) => pushed.push(href) }) }));
import Play from "./Play";

type Answer = { status?: string; check?: boolean; fen: string; moves: string[] };

/** A fake engine worker: answers legalmoves from `positions` (keyed by the last "position" line); searches wait for release(). */
class ScriptedWorker implements WorkerLike {
    sent: string[] = [];
    private onMessage: ((e: { data: unknown }) => void)[] = [];
    private position = "position startpos";
    private searching = false;
    private sanMap: Record<string, string> = { e2e4: "e4", e7e5: "e5", c7c5: "c5", g1f3: "Nf3", b8c6: "Nc6", f1c4: "Bc4", d2d4: "d4" };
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
        } else if (line === "san" || line.startsWith("san ")) {
            this.emit(["san", ...line.split(" ").slice(1).map((m) => this.sanMap[m] ?? m)].join(" "));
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
    /** The engine prints an info line. */
    info(line: string): void {
        this.emit(line);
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

function setup(positions = script(), request?: NewGameRequest) {
    if (request) void requestNewGame(request);
    const worker = new ScriptedWorker(positions);
    const createEngine = () => new PlyEngine(worker);
    const view = render(<Play createEngine={createEngine} />);
    const sq = (s: string) => view.container.querySelector<HTMLElement>(`[data-square="${s}"]`)!;
    return { worker, sq, ...view };
}

/** Lets queued engine replies, IndexedDB and React updates run. */
/** The last "go" command sent. */
const lastGo = (sent: string[]) => sent.filter((l) => l.startsWith("go ")).at(-1);

const settle = () => act(async () => {
    for (let i = 0; i < 10; i++) await Promise.resolve();
    await new Promise((r) => setTimeout(r, 15));
    for (let i = 0; i < 10; i++) await Promise.resolve();
});

beforeAll(() => {
    Object.defineProperty(window, "crossOriginIsolated", { value: true, configurable: true });
});
beforeEach(() => {
    globalThis.indexedDB = new IDBFactory();  // no game left over from another test
    resetStoreForTests();
    pushed.length = 0;
});
afterEach(cleanup);

describe("Play", () => {
    it("loads the engine, asks for the start position's moves, and waits for the human", async () => {
        const { worker } = setup();
        await settle();
        expect(worker.sent).toEqual(["uci", "position startpos", "legalmoves"]);
        expect(screen.getByRole("status").textContent).toBe("Your move.");
    });

    // The page's HTML shows before React runs it: nothing may look ready then
    // (the user, 2026-12-08: a tap on Moves before hydration did nothing).
    it("in the server's HTML: tabs and controls disabled, the page not ready", () => {
        const html = renderToString(<Play createEngine={() => new PlyEngine(new ScriptedWorker(script()))} />);
        const doc = new DOMParser().parseFromString(html, "text/html");
        const tabs = [...doc.querySelectorAll<HTMLButtonElement>('[role="tab"]')];
        expect(tabs.map((t) => t.textContent)).toEqual(["Thinking", "Moves"]);
        expect(tabs.every((t) => t.disabled)).toBe(true);
        expect([...doc.querySelectorAll<HTMLButtonElement>('nav[aria-label="Game controls"] button')].every((b) => b.disabled)).toBe(true);
        expect(doc.querySelector("main")?.getAttribute("data-ready")).toBe("false");
        expect(doc.querySelector("main")?.hasAttribute("data-hydrated")).toBe(false);
    });

    it("once running: tabs work at once, and data-ready turns true when the engine has answered", async () => {
        setup();
        expect(screen.getByRole("tab", { name: "Moves" })).toHaveProperty("disabled", false);
        await settle();
        expect(document.querySelector("main")?.getAttribute("data-ready")).toBe("true");
        await userEvent.click(screen.getByRole("tab", { name: "Moves" }));
        expect(screen.getByRole("tab", { name: "Moves" }).getAttribute("aria-selected")).toBe("true");
    });

    it("a move tapped while the engine is still loading is played once it answers", async () => {
        const worker = new ScriptedWorker(script());
        let uci: (() => void) | null = null;
        const post = worker.postMessage.bind(worker);
        worker.postMessage = (line: string) => {
            if (line === "uci") uci = () => post("uci");
            else post(line);
        };
        const view = render(<Play createEngine={() => new PlyEngine(worker)} />);
        const sq = (s: string) => view.container.querySelector<HTMLElement>(`[data-square="${s}"]`)!;
        await settle();
        expect(screen.getByRole("status").textContent).toBe("Loading Ply…");
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await act(async () => uci!());
        await settle();
        expect(worker.sent).toContain("position startpos moves e2e4");
        expect(sq("e4").querySelector('[data-piece^="w"]')).not.toBeNull();
    });

    it("a human move: position + legalmoves, then Ply searches and its bestmove is played", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        // The move's SAN is asked for before the position changes.
        expect(worker.sent.slice(3)).toEqual(["san e2e4", "position startpos moves e2e4", "legalmoves", "go depth 5 movetime 1500"]);
        expect(screen.getByRole("status").textContent).toBe("Ply is thinking…");
        expect(sq("e4").querySelector('[data-piece^="w"]')).not.toBeNull();
        expect(sq("e2").getAttribute("aria-label")).toBe("e2, empty, last move");
        await act(async () => worker.release());
        await settle();
        expect(worker.sent.slice(7)).toEqual(["san e7e5", "position startpos moves e2e4 e7e5", "legalmoves"]);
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
        expect(worker.sent.slice(7, 10)).toEqual(["stop", "position startpos", "legalmoves"]);
        expect(sq("e2").querySelector('[data-piece^="w"]')).not.toBeNull();
        expect(sq("e5").querySelector("[data-piece]")).toBeNull();  // the late bestmove e7e5 was dropped
        expect(screen.getByRole("status").textContent).toBe("Your move.");
    });

    it("a new game as Black (Home's request): Ply moves first, the board turns round", async () => {
        const { worker, sq, container } = setup(script(), { side: "black", settings: DEFAULT_SETTINGS });
        await settle();
        // Home's request comes from IndexedDB: wait for it rather than one settle() (a flake under load).
        await waitFor(() => expect(container.querySelector("[data-orientation]")?.getAttribute("data-orientation")).toBe("black"));
        await waitFor(() => expect(lastGo(worker.sent)).toBe("go depth 5 movetime 1500"), { timeout: 3000 });
        await act(async () => worker.release());
        await settle();
        expect(sq("e4").querySelector('[data-piece^="w"]')).not.toBeNull();
        expect(screen.getByRole("status").textContent).toBe("Your move.");
    });

    it("strength and time per move from Home: a depth cap plus movetime", async () => {
        const { worker, sq } = setup(script(), { side: "white", settings: { strength: "hard", moveTimeMs: 5000, clock: null } });
        await settle();
        // The phone's subtitle (the canvas's wording); your side is in your player bar.
        expect(screen.getByText("Hard · 5 s per move")).toBeTruthy();
        expect(screen.getByTestId("player-you").textContent).toContain("White");
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await waitFor(() => expect(lastGo(worker.sent)).toBe("go depth 9 movetime 5000"), { timeout: 3000 });
    });

    it("Max has no depth cap: movetime only", async () => {
        const { worker } = setup(script(), { side: "black", settings: { strength: "max", moveTimeMs: 1500, clock: null } });
        await settle();
        // Waits for the go itself: on a slow CI runner one settle() can end
        // before it is sent (run 47881359319: the last line was legalmoves).
        await waitFor(() => expect(lastGo(worker.sent)).toBe("go movetime 1500"), { timeout: 3000 });
    });

    it("a game in progress is resumed when Play opens again", async () => {
        const first = setup();
        await settle();
        await userEvent.click(first.sq("e2"));
        await userEvent.click(first.sq("e4"));
        await settle();
        await act(async () => first.worker.release());
        await settle();
        // The save is asynchronous (IndexedDB): wait for it, not a fixed time
        // (it flaked in CI: the second Play started before it had landed).
        await waitFor(async () => expect((await loadCurrent())?.game.moves).toEqual(["e2e4", "e7e5"]), { timeout: 3000 });
        cleanup();
        const again = setup();
        await waitFor(() => expect(again.worker.sent).toContain("position startpos moves e2e4 e7e5"), { timeout: 3000 });
        await settle();
        expect(again.sq("e5").querySelector("[data-piece]")?.getAttribute("data-piece")).toBe("bP");
        await userEvent.click(screen.getByRole("tab", { name: "Moves" }));
        expect(screen.getByTestId("move-list").textContent).toBe("1.e4e5");
    });

    it("New goes to Home, where new games start", async () => {
        setup();
        await settle();
        await userEvent.click(screen.getByRole("button", { name: "New" }));
        expect(pushed).toEqual(["/"]);
    });

    it("the panel shows Ply's search live: depth, White's score, and the PV in SAN", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        // Black to move: the engine's +35 for Black is -0.35 for White.
        await act(async () => {
            worker.info("info depth 1 score cp 20 nodes 30 nps 30000 time 1 pv e7e5");
            worker.info("info depth 2 score cp 35 nodes 900 nps 450000 time 2 pv e7e5 g1f3 b8c6");
            await new Promise((r) => setTimeout(r, 250));  // past the throttle
        });
        await settle();
        const panel = screen.getByTestId("thinking-panel");
        expect(panel.textContent).toContain("Ply is thinking");
        expect(screen.getByTestId("score").textContent).toBe("-0.35");
        expect(screen.getByTestId("best-line").textContent).toBe("1…e52.Nf3Nc6");
        expect(worker.sent).toContain("san e7e5 g1f3 b8c6");
        expect(screen.getByRole("meter").getAttribute("aria-valuetext")).toBe("-0.35");
        await act(async () => worker.release());
        await settle();
        expect(screen.getByTestId("thinking-panel").textContent).toContain("Ply’s view");
    });

    it("undo clears Ply's last search from the panel and the eval bar (it belonged to a position that's gone)", async () => {
        const { worker, sq } = setup(script({ "position startpos moves e2e4 e7e5": { fen: AFTER_E4_E5, moves: ["g1f3", "f1c4"] } }));
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await act(async () => {
            worker.info("info depth 5 score cp 27 nodes 5000 nps 192000 time 26 pv e7e5 g1f3");
            await new Promise((r) => setTimeout(r, 250));
        });
        await act(async () => worker.release());
        await settle();
        expect(screen.getByTestId("score").textContent).toBe("-0.27");
        await userEvent.click(screen.getByRole("button", { name: "Undo" }));
        await settle();
        expect(screen.getByTestId("score").textContent).toBe("…");
        expect(screen.getByTestId("thinking-panel").textContent).toContain("Undone. Ply will think after your move.");
        expect(screen.getByRole("meter").getAttribute("aria-valuetext")).toBe("no evaluation yet");
        // Your next move: the note goes (Ply is about to search).
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        expect(screen.getByTestId("thinking-panel").textContent).not.toContain("Undone");
    });

    it("a search that ends before the panel's first update still gets its line in SAN", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await act(async () => {
            worker.info("info depth 5 score cp 7 nodes 4000 time 6 pv e7e5 g1f3 b8c6");
            worker.release();  // at once: no throttled render in between
        });
        await settle();
        await act(async () => {
            await new Promise((r) => setTimeout(r, 150));
        });
        await settle();
        // Converted from the search's root position: the san request goes out
        // before the position after Ply's move is sent.
        const asked = worker.sent.indexOf("san e7e5 g1f3 b8c6");
        const moved = worker.sent.indexOf("position startpos moves e2e4 e7e5");
        expect(asked).toBeGreaterThan(-1);
        expect(moved).toBeGreaterThan(-1);
        expect(asked).toBeLessThan(moved);
        expect(screen.getByTestId("best-line").textContent).toBe("1…e52.Nf3Nc6");
    });

    async function playE4E5(worker: ScriptedWorker, sq: (s: string) => HTMLElement) {
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await act(async () => worker.release());
        await settle();
        await userEvent.click(screen.getByRole("tab", { name: "Moves" }));
    }

    it("viewing a past move shows its position, takes no moves, and sends nothing to the engine", async () => {
        const { worker, sq } = setup();
        await playE4E5(worker, sq);
        const sent = worker.sent.length;
        await userEvent.click(screen.getByRole("button", { name: "Move 1 for White: e4" }));
        expect(worker.sent.length).toBe(sent);
        expect(sq("e4").querySelector("[data-piece]")?.getAttribute("data-piece")).toBe("wP");
        expect(sq("e5").querySelector("[data-piece]")).toBeNull();  // Black hasn't replied yet in that position
        expect(sq("e2").getAttribute("aria-label")).toContain("last move");
        expect(screen.getByText("Move 1 of 2")).toBeTruthy();
        await userEvent.click(sq("g1"));
        expect(sq("g1").classList).not.toContain("selected");
        await userEvent.click(screen.getByRole("button", { name: "First position" }));
        expect(sq("e2").querySelector("[data-piece]")?.getAttribute("data-piece")).toBe("wP");
        expect(worker.sent.length).toBe(sent);
        await userEvent.click(screen.getByRole("button", { name: "Back to game" }));
        expect(sq("e5").querySelector("[data-piece]")?.getAttribute("data-piece")).toBe("bP");
        expect(screen.getByText("Move 2 of 2")).toBeTruthy();
    });

    it("looking back while Ply thinks doesn't disturb the search; its move arrives, the view stays", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await userEvent.click(screen.getByRole("tab", { name: "Moves" }));
        await userEvent.click(screen.getByRole("button", { name: "First position" }));
        expect(worker.isSearching).toBe(true);
        expect(worker.sent).not.toContain("stop");
        await act(async () => worker.release());
        await settle();
        expect(screen.getByRole("button", { name: "Move 1 for Black: e5" })).toBeTruthy();
        expect(screen.getByText("Move 0 of 2")).toBeTruthy();
        expect(sq("e2").querySelector("[data-piece]")?.getAttribute("data-piece")).toBe("wP");  // still the start position
    });

    it("arrow keys, Home and End step through the moves (not while the board has focus)", async () => {
        const { worker, sq } = setup();
        await playE4E5(worker, sq);
        await userEvent.keyboard("{ArrowLeft}");
        expect(screen.getByText("Move 1 of 2")).toBeTruthy();
        await userEvent.keyboard("{Home}");
        expect(screen.getByText("Move 0 of 2")).toBeTruthy();
        await userEvent.keyboard("{ArrowRight}");
        expect(screen.getByText("Move 1 of 2")).toBeTruthy();
        await userEvent.keyboard("{End}");
        expect(screen.getByText("Move 2 of 2")).toBeTruthy();
        sq("e2").focus();
        await userEvent.keyboard("{ArrowLeft}");  // the board's own square focus, not move stepping
        expect(screen.getByText("Move 2 of 2")).toBeTruthy();
    });

    it("the Moves tab lists the game in SAN from the engine", async () => {
        const { worker, sq } = setup();
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await act(async () => worker.release());
        await settle();
        await userEvent.click(screen.getByRole("tab", { name: "Moves" }));
        expect(screen.getByTestId("move-list").textContent).toBe("1.e4e5");
        expect(screen.getByRole("button", { name: "Move 1 for White: e4" })).toBeTruthy();
    });

    it("Hide turns the thinking off and is remembered", async () => {
        localStorage.removeItem("ply.showThinking");
        setup();
        await settle();
        expect(screen.queryByTestId("thinking-panel")).not.toBeNull();
        await userEvent.click(screen.getByRole("button", { name: "Hide" }));
        expect(screen.queryByTestId("thinking-panel")).toBeNull();
        expect(screen.queryByRole("meter")).toBeNull();
        expect(localStorage.getItem("ply.showThinking")).toBe("false");
        await userEvent.click(screen.getByRole("button", { name: "Show" }));
        expect(screen.queryByTestId("thinking-panel")).not.toBeNull();
    });

    it("clock game at Max: clocks shown, the engine gets wtime/btime/winc/binc, no undo", async () => {
        const { worker, sq } = setup(script(), { side: "white", settings: { strength: "max", moveTimeMs: 1500, clock: "3+2" } });
        await settle();
        expect(screen.getByText(/Max · 3 [+] 2 clock/)).toBeTruthy();
        expect(screen.getByTestId("clock-white").textContent).toBe("3:00");
        expect(screen.getByTestId("clock-black").textContent).toBe("3:00");
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        // White: 180 s minus the move, plus 2 s; Black's clock started when White moved.
        const m = worker.sent.at(-1)!.match(/^go wtime (\d+) btime (\d+) winc 2000 binc 2000$/);
        expect(m).not.toBeNull();
        expect(Number(m![1])).toBeGreaterThan(178_000);
        expect(Number(m![1])).toBeLessThanOrEqual(182_000);
        expect(Number(m![2])).toBeGreaterThan(179_000);
        expect(Number(m![2])).toBeLessThanOrEqual(180_000);
        expect(screen.getByRole("button", { name: "Undo" })).toHaveProperty("disabled", true);
    });

    it("clock game with a depth cap: depth plus a per-move budget from the clock", async () => {
        const { worker, sq } = setup(script(), { side: "white", settings: { strength: "medium", moveTimeMs: 1500, clock: "5+3" } });
        // Moves only once the clock game has replaced Play's blank one and its
        // legal moves are in, as a player would: on a slow CI runner the
        // clicks once went to the blank game, so no move and no go.
        await waitFor(
            () => {
                expect(screen.getByTestId("clock-white")).toBeTruthy();
                expect(screen.getByRole("status").textContent).toBe("Your move.");
            },
            { timeout: 3000 },
        );
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        // Black has 300 s (minus the few ms since White moved): 300000/30 + 3/4 of 3000 = 12250 ms.
        // Waits for the go itself: on a slow runner (CI, once) it wasn't yet the last command sent.
        const go = await waitFor(() => {
            const line = worker.sent.find((l) => l.startsWith("go "));
            expect(line).toBeDefined();
            return line!;
        }, { timeout: 3000 });
        const m = go.match(/^go depth 5 movetime (\d+)$/);
        expect(m, go).not.toBeNull();
        expect(Number(m![1])).toBeGreaterThan(12_200);
        expect(Number(m![1])).toBeLessThanOrEqual(12_250);
    });

    it("Why? opens the canvas's Coming soon explanation, and Got it closes it", async () => {
        setup(script(), { side: "white", settings: { strength: "medium", moveTimeMs: 1500, clock: null } });
        await settle();
        await userEvent.click(screen.getByRole("button", { name: /^Why\?/ }));
        const dialog = await screen.findByRole("dialog", { name: "Why?" });  // loaded on demand
        expect(dialog.textContent).toContain("Coming soon");
        expect(dialog.textContent).toContain("Ply will explain the idea behind a move in plain words");
        await userEvent.click(screen.getByRole("button", { name: "Got it" }));
        expect(screen.queryByRole("dialog", { name: "Why?" })).toBeNull();
    });

    it("a clock that runs out loses on time", async () => {
        setup(script(), { side: "white", settings: { strength: "medium", moveTimeMs: 1500, clock: "3+2" } });
        await settle();
        // The game starts from Home's request (IndexedDB) and White's clock once the first
        // position is answered: wait for it to run before moving time on, or on a slow
        // machine the clock would start from the moved-on time and never run out.
        await waitFor(() => expect(screen.getByTestId("clock-white").classList).toContain("clockRunning"), { timeout: 3000 });
        const real = performance.now.bind(performance);
        const spy = vi.spyOn(performance, "now").mockImplementation(() => real() + 200_000);
        try {
            await waitFor(() => expect(screen.getByRole("status").textContent).toBe("Ply wins on time (0-1)."), { timeout: 3000 });
            expect(screen.getByTestId("clock-white").textContent).toBe("0:00.0");
            expect(screen.getByRole("button", { name: "Resign" })).toHaveProperty("disabled", true);
        } finally {
            spy.mockRestore();
        }
    });

    it("game over: the canvas's modal with the result, then Rematch with the same side and settings", async () => {
        const { worker, sq } = setup(script({ "position startpos moves e2e4": { status: "checkmate", check: true, fen: AFTER_E4, moves: [] } }));
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        const dialog = screen.getByRole("dialog", { name: "Checkmate." });
        expect(dialog.textContent).toContain("You win");
        expect(dialog.textContent).toContain("You mated Ply with e4 on move 1.");
        expect(dialog.textContent).toContain("1–0");
        expect(dialog.textContent).toContain("Ply · Medium");
        expect(screen.getByRole("button", { name: "Export PGN" })).toHaveProperty("disabled", false);
        const sent = worker.sent.length;
        await userEvent.click(screen.getByRole("button", { name: "Rematch" }));
        await settle();
        expect(screen.queryByRole("dialog")).toBeNull();
        expect(worker.sent.slice(sent)).toEqual(["position startpos", "legalmoves"]);
        // The phone's subtitle (the canvas's wording); your side is in your player bar.
        expect(screen.getByText("Medium · 1.5 s per move")).toBeTruthy();
        expect(screen.getByTestId("player-you").textContent).toContain("White");
    });

    it("a finished game is saved on the device, once", async () => {
        const before = (await listGames()).length;
        const { sq } = setup(script({ "position startpos moves e2e4": { status: "checkmate", check: true, fen: AFTER_E4, moves: [] } }));
        await settle();
        await userEvent.click(sq("e2"));
        await userEvent.click(sq("e4"));
        await settle();
        await act(async () => {
            await new Promise((r) => setTimeout(r, 50));
        });
        const games = await listGames();
        expect(games.length).toBe(before + 1);
        await userEvent.click(screen.getByRole("button", { name: "Analyse" }));
        expect(pushed).toEqual([`/analysis/#game=${games[0]!.id}`]);
        expect(games[0]).toMatchObject({ result: "1-0", reason: "checkmate", yours: "win", strength: "Medium", plies: 1 });
        expect(games[0]!.pgn).toContain("1. e4 1-0");
    });

    // Play keeps the last game for Home's "Continue game", ended or not, and
    // reopens it. Once, each reopening saved an ended game again: a game
    // deleted from Saved came back, and one that wasn't got a copy.
    const finishAndReopen = async (between: () => Promise<void>) => {
        const positions = script({ "position startpos moves e2e4": { status: "checkmate", check: true, fen: AFTER_E4, moves: [] } });
        const first = setup(positions);
        await settle();
        await userEvent.click(first.sq("e2"));
        await userEvent.click(first.sq("e4"));
        await waitFor(async () => expect((await loadCurrent())?.savedId).toBeTruthy(), { timeout: 3000 });
        cleanup();
        await between();
        const again = setup(positions);
        await waitFor(() => expect(again.worker.sent).toContain("position startpos moves e2e4"), { timeout: 3000 });
        await settle();
        await act(async () => {
            await new Promise((r) => setTimeout(r, 50));
        });
    };

    it("a game deleted from Saved stays deleted when Play reopens it", async () => {
        await finishAndReopen(async () => {
            const [g] = await listGames();
            await deleteGame(g!.id);
        });
        expect(await listGames()).toEqual([]);
        // Its window is back, without Analyse (nothing to analyse).
        expect(screen.getByRole("dialog", { name: "Checkmate." })).toBeTruthy();
        expect(screen.queryByRole("button", { name: "Analyse" })).toBeNull();
    });

    it("a finished game reopened in Play isn't saved twice, and Analyse still opens it", async () => {
        await finishAndReopen(async () => {});
        const games = await listGames();
        expect(games.length).toBe(1);
        await userEvent.click(await screen.findByRole("button", { name: "Analyse" }));
        expect(pushed).toEqual([`/analysis/#game=${games[0]!.id}`]);
    });

    it("the modal closes and the result stays; resignation and time have their own words", async () => {
        setup();
        await settle();
        await userEvent.click(screen.getByRole("button", { name: "Resign" }));
        expect(screen.getByRole("dialog", { name: "You resigned." }).textContent).toContain("Ply wins by resignation on move 1.");
        expect(screen.getByRole("dialog").textContent).toContain("1 move");
        expect(screen.getByRole("dialog").textContent).not.toContain("1 moves");
        await userEvent.click(screen.getByRole("button", { name: "Close" }));
        expect(screen.queryByRole("dialog")).toBeNull();
        expect(screen.getByRole("status").textContent).toBe("Ply wins by resignation (0-1).");
    });

    it("resign ends the game", async () => {
        setup();
        await settle();
        await userEvent.click(screen.getByRole("button", { name: "Resign" }));
        expect(screen.getByRole("status").textContent).toBe("Ply wins by resignation (0-1).");
    });

    it("the Android app in the background: the cut-short search's move is thrown away, Ply searches again on return", async () => {
        // The app's side, as lib/native.ts sees it: "pause" comes before the
        // stopped search's bestmove (the app posts it first, then sends stop).
        resetNativeForTests();
        vi.stubEnv("NEXT_PUBLIC_PLY_TARGET", "android");
        const listeners: ((e: { data: unknown }) => void)[] = [];
        const port: NativePort = { postMessage: () => {}, addEventListener: (_t, fn) => listeners.push(fn) };
        (window as unknown as { PlyNative?: NativePort }).PlyNative = port;
        const app = (data: string) => act(async () => listeners.forEach((fn) => fn({ data })));
        try {
            const { worker, sq } = setup();
            await settle();
            await userEvent.click(sq("e2"));
            await userEvent.click(sq("e4"));
            await settle();
            expect(lastGo(worker.sent)).toBe("go depth 5 movetime 1500");
            const goes = () => worker.sent.filter((l) => l.startsWith("go ")).length;
            await app("pause");
            await act(async () => worker.release());  // the bestmove of the search the app stopped
            await settle();
            expect(sq("e5").querySelector("[data-piece]")).toBeNull();
            expect(goes()).toBe(1);  // nothing searches while away
            await app("resume");
            await settle();
            expect(goes()).toBe(2);
            expect(lastGo(worker.sent)).toBe("go depth 5 movetime 1500");
            await act(async () => worker.release());
            await settle();
            expect(sq("e5").querySelector('[data-piece^="b"]')).not.toBeNull();
            expect(screen.getByRole("status").textContent).toBe("Your move.");
        } finally {
            delete (window as unknown as { PlyNative?: NativePort }).PlyNative;
            vi.unstubAllEnvs();
            resetNativeForTests();
        }
    });

    it("the Android app in the background: a clock game's clocks stop, and start again on return", async () => {
        resetNativeForTests();
        vi.stubEnv("NEXT_PUBLIC_PLY_TARGET", "android");
        const listeners: ((e: { data: unknown }) => void)[] = [];
        const port: NativePort = { postMessage: () => {}, addEventListener: (_t, fn) => listeners.push(fn) };
        (window as unknown as { PlyNative?: NativePort }).PlyNative = port;
        const app = (data: string) => act(async () => listeners.forEach((fn) => fn({ data })));
        let now = 1000;
        const clockSpy = vi.spyOn(performance, "now").mockImplementation(() => now);
        try {
            setup(script(), { side: "white", settings: { strength: "max", moveTimeMs: 1500, clock: "3+2" } });
            await settle();
            now += 10_000;  // White's clock runs: 10 s
            await app("pause");
            await settle();
            now += 60_000;  // a minute in the background costs nothing
            await app("resume");
            await settle();
            now += 5_000;
            await act(async () => new Promise((r) => setTimeout(r, 300)));
            expect(screen.getByTestId("clock-white").textContent).toBe("2:45");
        } finally {
            clockSpy.mockRestore();
            delete (window as unknown as { PlyNative?: NativePort }).PlyNative;
            vi.unstubAllEnvs();
            resetNativeForTests();
        }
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

    // The forced failure: a browser without WebAssembly SIMD (lib/support).
    it("a browser without WebAssembly SIMD: the engine isn't started, the too-old screen says to update", async () => {
        const validate = vi.spyOn(WebAssembly, "validate").mockReturnValue(false);
        try {
            const { worker } = setup();
            await settle();
            expect(worker.sent).toEqual([]);
            expect(screen.getByRole("status").textContent).toBe("This browser is too old for Ply's engine.");
            const alert = screen.getByRole("alert");
            expect(alert.textContent).toContain("This browser is too old for Ply");
            expect(alert.textContent).toContain("ENGINE_UNSUPPORTED");
            expect(alert.textContent).toContain("Chrome 91+, Firefox 89+ or Safari 16.4+");
        } finally {
            validate.mockRestore();
        }
    });
});
