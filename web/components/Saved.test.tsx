// @vitest-environment jsdom
import "fake-indexeddb/auto";
import { IDBFactory } from "fake-indexeddb";
import { act, cleanup, render, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { listGames, resetStoreForTests, saveGame, type SavedGame } from "@/lib/store";
import Saved, { shortDate } from "./Saved";
import { controls, isDisabled, readyOf, serverHtml } from "@/test/ready";

const settle = () => act(async () => void (await new Promise((r) => setTimeout(r, 20))));
const game = (id: string, savedAt: number, yours: SavedGame["yours"], reason: string): SavedGame => ({
    id,
    savedAt,
    pgn: "[Event \"Casual game\"]\n\n1. e4 *\n",
    result: yours === "win" ? "1-0" : yours === "loss" ? "0-1" : "1/2-1/2",
    reason,
    yours,
    humanSide: "white",
    strength: "Medium",
    clock: null,
    plies: 61,
    finalFen: "3Q2k1/5ppp/8/8/8/8/5PPP/6K1 b - - 1 31",
});

beforeEach(() => {
    globalThis.indexedDB = new IDBFactory();
    resetStoreForTests();
});
afterEach(cleanup);

describe("Saved games", () => {
    // The user's rule (2026-12-08): nothing looks tappable before it works.
    it("not ready until React runs it and the games are read; then ready, its filters enabled", async () => {
        const doc = serverHtml(<Saved />);
        expect(readyOf(doc)).toBe("false");
        expect(controls(doc).every(isDisabled)).toBe(true);
        await saveGame(game("a", Date.now(), "win", "checkmate"));
        render(<Saved />);
        expect(readyOf()).toBe("false");
        await waitFor(() => expect(readyOf()).toBe("true"));
        expect(controls().length).toBeGreaterThan(0);
        expect(controls().every((c) => !isDisabled(c))).toBe(true);
    });

    it("the empty state: start a game or import a PGN", async () => {
        render(<Saved />);
        // Each test has its own IndexedDB (beforeEach); the list loads from it
        // asynchronously, so wait for it rather than a fixed 20 ms (that failed
        // under load, in the full run).
        expect(await screen.findByRole("heading", { name: "No saved games yet" })).toBeTruthy();
        expect(screen.getByRole("link", { name: /Start a game/ }).getAttribute("href")).toBe("/");
        expect(screen.getByRole("link", { name: "or import a PGN" }).getAttribute("href")?.replace(/\/$/, "")).toBe("/analysis");
    });

    it("lists games newest first with result, date, moves and how it ended; filters", async () => {
        const now = new Date();
        await saveGame(game("a", new Date(now.getFullYear(), 11, 5).getTime(), "win", "checkmate"));
        await saveGame(game("b", new Date(now.getFullYear(), 11, 6).getTime(), "draw", "repetition"));
        render(<Saved />);
        await screen.findByText("2 games");
        const cards = screen.getAllByRole("listitem");
        expect(cards.map((c) => c.textContent)).toEqual([
            expect.stringContaining("You vs Ply · MediumDraw6 Dec · 31 moves · rep."),
            expect.stringContaining("You vs Ply · MediumWin5 Dec · 31 moves · mate"),
        ]);
        expect(screen.getByText("2 games")).toBeTruthy();
        await userEvent.click(screen.getByRole("radio", { name: "Wins" }));
        expect(screen.getAllByRole("listitem")).toHaveLength(1);
        await userEvent.click(screen.getByRole("radio", { name: "Losses" }));
        expect(screen.getByText("No losses yet.")).toBeTruthy();
    });

    it("Open in Analysis links to the game; Delete asks first, then removes it from the device", async () => {
        await saveGame(game("a", 1000, "loss", "resignation"));
        render(<Saved />);
        expect((await screen.findByRole("link", { name: /Open in Analysis/ })).getAttribute("href")?.replace(/\/(?=#)/, "")).toBe("/analysis#game=a");
        await userEvent.click(screen.getByRole("button", { name: "Delete game" }));
        expect(screen.getByRole("alertdialog", { name: "Delete this game?" })).toBeTruthy();
        await userEvent.click(screen.getByRole("button", { name: "Cancel" }));
        expect(await listGames()).toHaveLength(1);
        await userEvent.click(screen.getByRole("button", { name: "Delete game" }));
        await userEvent.click(screen.getByRole("button", { name: "Delete" }));
        await settle();
        expect(await listGames()).toHaveLength(0);
        expect(await screen.findByRole("heading", { name: "No saved games yet" })).toBeTruthy();
    });

    it("shows the newest 40, then more on request", async () => {
        for (let i = 0; i < 45; i++) await saveGame(game(`g${String(i).padStart(2, "0")}`, 1000 + i, "win", "checkmate"));
        render(<Saved />);
        await waitFor(() => expect(screen.getAllByRole("listitem")).toHaveLength(40));
        await userEvent.click(screen.getByRole("button", { name: "Show 5 more (5 left)" }));
        expect(screen.getAllByRole("listitem")).toHaveLength(45);
    });

    it("dates: day and month this year, with the year otherwise", () => {
        const now = new Date(2026, 11, 6);
        expect(shortDate(new Date(2026, 11, 5).getTime(), now)).toBe("5 Dec");
        expect(shortDate(new Date(2025, 0, 2).getTime(), now)).toBe("2 Jan 2025");
    });
});
