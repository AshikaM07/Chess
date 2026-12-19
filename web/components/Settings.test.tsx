// @vitest-environment jsdom
import "fake-indexeddb/auto";
import { IDBFactory } from "fake-indexeddb";
import { act, cleanup, render, screen, waitFor } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { loadPrefs } from "@/lib/prefs";
import { countGames, resetStoreForTests, saveGame } from "@/lib/store";
import Settings from "./Settings";
import { controls, isDisabled, readyOf, serverHtml } from "@/test/ready";

const settle = () => act(async () => void (await new Promise((r) => setTimeout(r, 20))));

beforeEach(() => {
    globalThis.indexedDB = new IDBFactory();
    resetStoreForTests();
    localStorage.clear();
    delete document.documentElement.dataset.theme;
});
afterEach(() => {
    cleanup();
    vi.unstubAllEnvs();
});

describe("Settings", () => {
    // The user's rule (2026-12-08): a change before the saved settings are read
    // would be overwritten when they arrive, so nothing works until then.
    it("not ready until React runs it and the settings are read: its choices disabled until then", async () => {
        const doc = serverHtml(<Settings />);
        expect(readyOf(doc)).toBe("false");
        expect(controls(doc).every(isDisabled)).toBe(true);
        render(<Settings />);
        expect(isDisabled(screen.getByRole("radio", { name: "Light" }))).toBe(true);
        // Waits for the read (IndexedDB), not a fixed 20 ms: run 50460849933
        // was still reading at 20 ms on a busy CI runner.
        await waitFor(() => expect(readyOf()).toBe("true"));
        expect(isDisabled(screen.getByRole("radio", { name: "Light" }))).toBe(false);
    });

    it("theme, board colours, coordinates, dots and default strength: applied at once and kept", async () => {
        render(<Settings />);
        await settle();
        await userEvent.click(screen.getByRole("radio", { name: "Light" }));
        await userEvent.click(screen.getByRole("radio", { name: "Walnut" }));
        await userEvent.click(screen.getByRole("switch", { name: "Show coordinates" }));
        await userEvent.click(screen.getByRole("switch", { name: "Show legal-move dots" }));
        await userEvent.click(screen.getByRole("radio", { name: "Hard" }));
        await settle();
        const el = document.documentElement;
        expect([el.dataset.theme, el.dataset.board, el.dataset.coords, el.dataset.dots]).toEqual(["light", "walnut", "false", "false"]);
        expect(await loadPrefs()).toEqual({ theme: "light", board: "walnut", coords: false, dots: false, defaultStrength: "hard" });
        expect(JSON.parse(localStorage.getItem("ply.prefs")!).theme).toBe("light");
    });

    it("Sounds and Ply Line are marked coming soon, not pretended", async () => {
        render(<Settings />);
        await settle();
        expect(isDisabled(screen.getByRole("switch", { name: /Sounds/ }))).toBe(true);
        expect(isDisabled(screen.getByRole("button", { name: /Ply Line/ }))).toBe(true);
    });

    it("storage: the count, and Clear all games after a confirmation", async () => {
        for (const id of ["a", "b"]) {
            await saveGame({ id, savedAt: 1, pgn: "", result: "1-0", reason: "checkmate", yours: "win", humanSide: "white", strength: "Medium", clock: null, plies: 1, finalFen: "8/8/8/8/8/8/8/8 w - - 0 1" });
        }
        render(<Settings />);
        await settle();
        expect(screen.getByText(/2 saved games\./)).toBeTruthy();
        await userEvent.click(screen.getByRole("button", { name: /Clear all games/ }));
        await userEvent.click(screen.getByRole("button", { name: "Delete all" }));
        await settle();
        expect(await countGames()).toBe(0);
        expect(screen.getByText(/0 saved games\./)).toBeTruthy();
    });

    it("in the Android app: the uninstall note, and no install section", async () => {
        vi.stubEnv("NEXT_PUBLIC_PLY_TARGET", "android");
        render(<Settings />);
        await settle();
        expect(screen.getByText(/Saved games are stored in the app\. Export them before uninstalling\./)).toBeTruthy();
        expect(screen.queryByText(/Clearing your browser data/)).toBeNull();
        expect(screen.queryByRole("heading", { name: "App" })).toBeNull();
    });

    it("in a browser: the browser-data note and the install section", async () => {
        render(<Settings />);
        await settle();
        expect(screen.getByText(/Clearing your browser data removes them too\./)).toBeTruthy();
        expect(screen.getByRole("heading", { name: "App" })).toBeTruthy();
    });
});
