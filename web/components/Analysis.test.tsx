// @vitest-environment jsdom
import "fake-indexeddb/auto";
import { IDBFactory } from "fake-indexeddb";
import { act, cleanup, fireEvent, render, screen, within } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { PlyEngine, type WorkerLike } from "@/lib/ply-engine";
import { resetStoreForTests, saveGame } from "@/lib/store";
import Analysis, { ANALYSIS_MS } from "./Analysis";
import { controls, isDisabled, readyOf, serverHtml } from "@/test/ready";

// A fake engine for Analysis: reads SAN from a table, answers legalmoves with a FEN naming the position.
const SAN: Record<string, string> = { e4: "e2e4", e5: "e7e5", Nf3: "g1f3", Nc6: "b8c6", Bb5: "f1b5" };
class FakeWorker implements WorkerLike {
    sent: string[] = [];
    private fns: ((e: { data: unknown }) => void)[] = [];
    private pos = "startpos";
    private searching = false;
    postMessage(line: string): void {
        this.sent.push(line);
        if (line === "uci") this.emit("id name Ply", "uciok");
        else if (line.startsWith("position ")) this.pos = line.slice(9);
        else if (line === "legalmoves") {
            const n = this.pos.includes(" moves ") ? this.pos.split(" moves ")[1]!.split(" ").length : 0;
            // The start position, then a bare board per later position (only the side and move number matter here).
            const fen = n === 0 ? "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1" : `4k3/8/8/8/8/8/8/4K3 ${n % 2 ? "b" : "w"} - - 0 ${Math.floor(n / 2) + 1}`;
            this.emit(`legalmoves status ongoing check no fen ${fen} moves a2a3`);
        } else if (line.startsWith("fromsan")) {
            const out: string[] = [];
            const toks = line.split(" ").slice(1);
            for (const [i, t] of toks.entries()) {
                if (!SAN[t]) {
                    this.emit(`fromsan ${out.join(" ")} error ${i + 1} illegal ${t}`.replace("fromsan  error", "fromsan error"));
                    return;
                }
                out.push(SAN[t]!);
            }
            this.emit(["fromsan", ...out].join(" "));
        } else if (line.startsWith("san")) this.emit(["san", ...line.split(" ").slice(1).map((u) => Object.entries(SAN).find(([, v]) => v === u)?.[0] ?? u)].join(" "));
        else if (line.startsWith("go")) this.searching = true;
        else if (line === "stop" && this.searching) {
            this.searching = false;
            this.emit("bestmove a2a3");
        }
    }
    addEventListener(type: "message" | "error", fn: (e: never) => void): void {
        if (type === "message") this.fns.push(fn as (e: { data: unknown }) => void);
    }
    terminate(): void {}
    info(line: string) {
        this.emit(line);
    }
    private emit(...lines: string[]) {
        queueMicrotask(() => lines.forEach((l) => this.fns.forEach((f) => f({ data: l }))));
    }
}

const settle = () =>
    act(async () => {
        for (let i = 0; i < 10; i++) await Promise.resolve();
        await new Promise((r) => setTimeout(r, 20));
        for (let i = 0; i < 10; i++) await Promise.resolve();
    });

function setup() {
    const worker = new FakeWorker();
    const view = render(<Analysis createEngine={() => new PlyEngine(worker)} />);
    return { worker, ...view };
}

const PGN = '[Event "Casual game"]\n[Date "2026.12.06"]\n[White "You"]\n[Black "Ply (Medium)"]\n[Result "*"]\n\n1. e4 e5 2. Nf3 Nc6 3. Bb5 *';

beforeAll(() => {
    Object.defineProperty(window, "crossOriginIsolated", { value: true, configurable: true });
});
beforeEach(() => {
    globalThis.indexedDB = new IDBFactory();
    resetStoreForTests();
    window.location.hash = "";
});
afterEach(cleanup);

describe("Analysis", () => {
    it("checks pasted PGN as you type: valid, with the players and half-moves", async () => {
        setup();
        await settle();
        fireEvent.change(screen.getByLabelText("PGN text"), { target: { value: PGN } });
        await settle();
        expect(screen.getByRole("status").textContent).toBe("Valid PGN · 5 half-moves · White: You · Black: Ply (Medium)");
        expect(isDisabled(screen.getByRole("button", { name: /Analyse game/ }))).toBe(false);
    });

    it("bad text: a parse error or an illegal move, with line and column", async () => {
        setup();
        await settle();
        fireEvent.change(screen.getByLabelText("PGN text"), { target: { value: "1. e4 {never closed" } });
        await settle();
        expect(screen.getByRole("status").textContent).toBe("Line 1, column 7: this comment never closes ('}' missing)");
        fireEvent.change(screen.getByLabelText("PGN text"), { target: { value: "1. e4 e5\n2. Ke9 *" } });
        await settle();
        expect(screen.getByRole("status").textContent).toBe("Line 2, column 4: 'Ke9' isn't a legal move for White at move 2");
        expect(isDisabled(screen.getByRole("button", { name: /Analyse game/ }))).toBe(true);
    });

    it("several games: pick one", async () => {
        setup();
        await settle();
        fireEvent.change(screen.getByLabelText("PGN text"), { target: { value: `${PGN}\n\n[Event "Two"]\n[White "A"]\n[Black "B"]\n\n1. e4 e5 *` } });
        await settle();
        expect(screen.getByText("2 games in this PGN: pick one")).toBeTruthy();
        await userEvent.selectOptions(screen.getByLabelText("Game"), "1");
        await settle();
        expect(screen.getByRole("status").textContent).toBe("Valid PGN · 2 half-moves · White: A · Black: B");
    });

    it("Analyse game: the moves, stepping, and Ply analysing each position for at most the cap", async () => {
        const { worker } = setup();
        await settle();
        fireEvent.change(screen.getByLabelText("PGN text"), { target: { value: PGN } });
        await settle();
        await userEvent.click(screen.getByRole("button", { name: /Analyse game/ }));
        await settle();
        expect(screen.getByRole("heading", { level: 1 }).textContent).toBe("You vs Ply (Medium)");
        expect(screen.getByTestId("move-list").textContent).toContain("Bb5");
        expect(worker.sent.at(-1)).toBe(`go movetime ${ANALYSIS_MS}`);
        await act(async () => {
            worker.info("info depth 3 score cp 40 nodes 900 time 5 pv a7a6 b5a4");
            await new Promise((r) => setTimeout(r, 250));
        });
        await settle();
        expect(screen.getByTestId("best-move-arrow").getAttribute("data-move")).toBe("a7a6");
        const before = worker.sent.length;
        await userEvent.click(screen.getByRole("button", { name: "Previous move" }));
        await settle();
        // Stepping stops the old analysis and starts one on the new position.
        expect(worker.sent.slice(before)).toEqual(["stop", expect.stringMatching(/^position fen /), `go movetime ${ANALYSIS_MS}`]);
        expect(screen.queryByTestId("best-move-arrow")).toBeNull();
    });

    it("phone: All moves opens the whole game in a sheet; a move there shows its position and the sheet stays", async () => {
        setup();
        await settle();
        fireEvent.change(screen.getByLabelText("PGN text"), { target: { value: PGN } });
        await settle();
        await userEvent.click(screen.getByRole("button", { name: /Analyse game/ }));
        await settle();
        await userEvent.click(screen.getByRole("button", { name: "All moves" }));
        const sheet = screen.getByRole("dialog", { name: "All moves" });
        const first = within(sheet).getByRole("button", { name: /^Move 1 for White: / });
        await userEvent.click(first);
        await settle();
        expect(first.getAttribute("aria-current")).toBe("step");
        expect(screen.getByRole("dialog", { name: "All moves" })).toBeTruthy();
        await userEvent.click(within(sheet).getByRole("button", { name: "Close moves" }));
        expect(screen.queryByRole("dialog", { name: "All moves" })).toBeNull();
    });

    // The user's rule (2026-12-08): nothing looks tappable before it works.
    // Analyse game does nothing until the engine answers.
    it("Import PGN: not ready, its text box and buttons disabled, until React runs it and the engine answers", async () => {
        const doc = serverHtml(<Analysis createEngine={() => new PlyEngine(new FakeWorker())} />);
        expect(readyOf(doc)).toBe("false");
        expect(controls(doc).every(isDisabled)).toBe(true);
        const worker = new FakeWorker();
        let uci: (() => void) | null = null;
        const post = worker.postMessage.bind(worker);
        worker.postMessage = (line: string) => (line === "uci" ? (uci = () => post("uci")) : post(line));
        render(<Analysis createEngine={() => new PlyEngine(worker)} />);
        await settle();
        expect(readyOf()).toBe("false");
        expect(isDisabled(screen.getByLabelText("PGN text"))).toBe(true);
        await act(async () => uci!());
        await settle();
        expect(readyOf()).toBe("true");
        expect(isDisabled(screen.getByLabelText("PGN text"))).toBe(false);
    });

    it("Analysis of a saved game: not ready until the game asked for in the address is open", async () => {
        await saveGame({
            id: "g2",
            savedAt: 1,
            pgn: PGN,
            result: "*",
            reason: "resignation",
            yours: "win",
            humanSide: "white",
            strength: "Medium",
            clock: null,
            plies: 5,
            finalFen: "8/8/8/8/8/8/8/8 b - - 0 3",
        });
        window.location.hash = "#game=g2";
        setup();
        expect(readyOf()).toBe("false");
        await settle();
        await settle();
        expect(screen.getByRole("heading", { level: 1 }).textContent).toBe("You vs Ply (Medium)");
        expect(readyOf()).toBe("true");
    });

    it("opens a saved game from #game=<id>", async () => {
        await saveGame({
            id: "g1",
            savedAt: 1,
            pgn: PGN.replace('[Result "*"]', '[Result "1-0"]').replace("3. Bb5 *", "3. Bb5 1-0"),
            result: "1-0",
            reason: "resignation",
            yours: "win",
            humanSide: "white",
            strength: "Medium",
            clock: null,
            plies: 5,
            finalFen: "8/8/8/8/8/8/8/8 b - - 0 3",
        });
        window.location.hash = "#game=g1";
        setup();
        await settle();
        await settle();
        expect(screen.getByRole("heading", { level: 1 }).textContent).toBe("You vs Ply (Medium)");
        expect(screen.getByText("2026.12.06 · 1–0")).toBeTruthy();
    });
});
