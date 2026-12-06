import "fake-indexeddb/auto";
import { IDBFactory } from "fake-indexeddb";
import { beforeEach, describe, expect, it } from "vitest";
import { newClock, startClock } from "./clock";
import { START_FEN, gameReducer, newGame, type GameState } from "./game";
import { canContinue, continueText, loadCurrent, requestNewGame, saveCurrent, takeNewGameRequest } from "./session";
import { DEFAULT_SETTINGS } from "./strength";
import { resetStoreForTests } from "./store";

beforeEach(() => {
    globalThis.indexedDB = new IDBFactory();
    resetStoreForTests();
});

function afterE4(): GameState {
    let g = newGame("white");
    g = gameReducer(g, { type: "legal", epoch: g.epoch, ply: 0, legal: { status: "ongoing", check: false, fen: START_FEN, moves: ["e2e4"] } });
    return gameReducer(g, { type: "move", uci: "e2e4" });
}

describe("session", () => {
    it("keeps the game in progress, with a running clock saved stopped", async () => {
        const clock = startClock(newClock({ baseMs: 180_000, incMs: 2000 }), "black", 1000);
        await saveCurrent({ game: afterE4(), settings: DEFAULT_SETTINGS, startedAt: 5, clock }, 11_000);
        const back = await loadCurrent();
        expect(back?.game.moves).toEqual(["e2e4"]);
        expect(back?.clock).toMatchObject({ white: 180_000, black: 170_000, running: null });
        expect(canContinue(back)).toBe(true);
        expect(continueText(back!)).toBe("You play White · move 1 · Ply to move");
    });

    it("a game with no move, or a finished one, can't be continued", async () => {
        expect(canContinue(undefined)).toBe(false);
        expect(canContinue({ game: newGame("white"), settings: DEFAULT_SETTINGS, startedAt: 0, clock: null })).toBe(false);
        const resigned = gameReducer(afterE4(), { type: "resign" });
        expect(canContinue({ game: resigned, settings: DEFAULT_SETTINGS, startedAt: 0, clock: null })).toBe(false);
    });

    it("a new-game request is taken once", async () => {
        await requestNewGame({ side: "black", settings: { ...DEFAULT_SETTINGS, strength: "hard" } });
        expect(await takeNewGameRequest()).toEqual({ side: "black", settings: { ...DEFAULT_SETTINGS, strength: "hard" } });
        expect(await takeNewGameRequest()).toBeUndefined();
    });

    it("restore resumes a game with a fresh epoch and asks for the position again", () => {
        const saved = afterE4();
        const g = gameReducer(newGame("white", 7), { type: "restore", state: saved });
        expect(g.moves).toEqual(["e2e4"]);
        expect(g.epoch).toBe(8);
        expect(g.legal).toBeNull();
    });
});
