// @vitest-environment jsdom
import "fake-indexeddb/auto";
import { IDBFactory } from "fake-indexeddb";
import { act, cleanup, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { START_FEN, gameReducer, newGame } from "@/lib/game";
import { saveCurrent, takeNewGameRequest } from "@/lib/session";
import { DEFAULT_SETTINGS } from "@/lib/strength";
import { resetStoreForTests } from "@/lib/store";
import Home from "./Home";
import { isDisabled, readyOf, serverHtml } from "@/test/ready";

const pushed: string[] = [];
vi.mock("next/navigation", () => ({ useRouter: () => ({ push: (href: string) => pushed.push(href) }) }));

const settle = () =>
    act(async () => {
        await new Promise((r) => setTimeout(r, 20));
    });

beforeEach(() => {
    globalThis.indexedDB = new IDBFactory();
    resetStoreForTests();
    pushed.length = 0;
});
afterEach(cleanup);

describe("Home", () => {
    // The user's rule (2026-12-08): nothing looks tappable before it works.
    it("not ready until React runs it and the saved game and strength are read: Start game disabled, then Continue and Start game work", async () => {
        const doc = serverHtml(<Home />);
        expect(readyOf(doc)).toBe("false");
        const start = [...doc.querySelectorAll("button")].find((b) => b.textContent?.includes("Start game"))!;
        expect(isDisabled(start)).toBe(true);
        let g = newGame("white");
        g = gameReducer(g, { type: "legal", epoch: g.epoch, ply: 0, legal: { status: "ongoing", check: false, fen: START_FEN, moves: ["e2e4"] } });
        g = gameReducer(g, { type: "move", uci: "e2e4" });
        await saveCurrent({ game: g, settings: DEFAULT_SETTINGS, startedAt: 0, clock: null }, 0);
        render(<Home />);
        expect(isDisabled(screen.getByRole("button", { name: /Start game/ }))).toBe(true);
        await settle();
        expect(readyOf()).toBe("true");
        expect(isDisabled(screen.getByRole("button", { name: /Start game/ }))).toBe(false);
        expect(screen.getByRole("link", { name: /Continue game/ })).toBeTruthy();
    });

    it("New game: the choices go to Play as a request", async () => {
        render(<Home />);
        await settle();
        await userEvent.click(screen.getByRole("radio", { name: "Black" }));
        await userEvent.click(screen.getByRole("radio", { name: "Hard" }));
        await userEvent.click(screen.getByRole("radio", { name: "5 + 3" }));
        await userEvent.click(screen.getByRole("button", { name: "Start game" }));
        await settle();
        expect(pushed).toEqual(["/play/"]);
        expect(await takeNewGameRequest()).toEqual({ side: "black", settings: { ...DEFAULT_SETTINGS, strength: "hard", clock: "5+3" } });
    });

    it("time per move: the slider, shown when there's no clock", async () => {
        render(<Home />);
        await settle();
        const slider = screen.getByLabelText("or time per move") as HTMLInputElement;
        expect(slider.value).toBe("1500");
        await userEvent.click(screen.getByRole("radio", { name: "3 + 2" }));
        expect(screen.queryByLabelText("or time per move")).toBeNull();
    });

    it("arrow keys move the choice in a segmented group", async () => {
        render(<Home />);
        await settle();
        screen.getByRole("radio", { name: "Medium" }).focus();
        await userEvent.keyboard("{ArrowRight}");
        expect(screen.getByRole("radio", { name: "Hard" }).getAttribute("aria-checked")).toBe("true");
        expect(document.activeElement).toBe(screen.getByRole("radio", { name: "Hard" }));
    });

    it("Continue game appears for a game in progress", async () => {
        let g = newGame("white");
        g = gameReducer(g, { type: "legal", epoch: g.epoch, ply: 0, legal: { status: "ongoing", check: false, fen: START_FEN, moves: ["e2e4"] } });
        g = gameReducer(g, { type: "move", uci: "e2e4" });
        await saveCurrent({ game: g, settings: DEFAULT_SETTINGS, startedAt: 0, clock: null }, 0);
        render(<Home />);
        await settle();
        const card = screen.getByRole("link", { name: /Continue game/ });
        expect(card.getAttribute("href")?.replace(/\/$/, "")).toBe("/play");
        expect(card.textContent).toContain("You vs Ply · Medium");
        expect(card.textContent).toContain("You play White · move 1 · Ply to move");
    });

    it("no Continue card without a game in progress; links to the other screens", async () => {
        render(<Home />);
        await settle();
        expect(screen.queryByText("Continue game")).toBeNull();
        for (const [name, href] of [["Saved games", "/saved/"], ["Analyse a game", "/analysis/"], ["Settings", "/settings/"], ["About", "/about/"]] as const) {
            // (Next's Link drops the trailing slash in tests; the export keeps it.)
            expect(screen.getAllByRole("link", { name }).some((a) => a.getAttribute("href")?.replace(/\/$/, "") === href.replace(/\/$/, ""))).toBe(true);
        }
    });
});
