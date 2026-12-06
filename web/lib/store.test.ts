import "fake-indexeddb/auto";
import { IDBFactory } from "fake-indexeddb";
import { beforeEach, describe, expect, it } from "vitest";
import { clearGames, countGames, deleteGame, getGame, kvDelete, kvGet, kvSet, listGames, newGameId, resetStoreForTests, saveGame, type SavedGame } from "./store";

const game = (id: string, savedAt: number, yours: SavedGame["yours"] = "win"): SavedGame => ({
    id,
    savedAt,
    pgn: `[Event "Casual game"]\n\n1. e4 *\n`,
    result: yours === "win" ? "1-0" : yours === "loss" ? "0-1" : "1/2-1/2",
    reason: "checkmate",
    yours,
    humanSide: "white",
    strength: "Medium",
    clock: null,
    plies: 1,
    finalFen: "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1",
});

beforeEach(() => {
    globalThis.indexedDB = new IDBFactory();  // a fresh, empty database per test
    resetStoreForTests();
});

describe("saved games (IndexedDB)", () => {
    it("saves, lists newest first, gets, counts and deletes", async () => {
        await saveGame(game("a", 1000));
        await saveGame(game("c", 3000, "draw"));
        await saveGame(game("b", 2000, "loss"));
        expect((await listGames()).map((g) => g.id)).toEqual(["c", "b", "a"]);
        expect(await countGames()).toBe(3);
        expect((await getGame("b"))?.yours).toBe("loss");
        await deleteGame("b");
        expect((await listGames()).map((g) => g.id)).toEqual(["c", "a"]);
        expect(await getGame("b")).toBeUndefined();
    });

    it("saving the same id again replaces it; clear removes all games but not other values", async () => {
        await saveGame(game("a", 1000));
        await saveGame({ ...game("a", 1000), plies: 9 });
        expect((await getGame("a"))?.plies).toBe(9);
        await kvSet("current", { moves: ["e2e4"] });
        await clearGames();
        expect(await countGames()).toBe(0);
        expect(await kvGet("current")).toEqual({ moves: ["e2e4"] });
        await kvDelete("current");
        expect(await kvGet("current")).toBeUndefined();
    });

    it("survives reopening the database (what a reload does)", async () => {
        await saveGame(game("a", 1000));
        resetStoreForTests();
        expect((await listGames()).map((g) => g.id)).toEqual(["a"]);
    });

    it("ids are unique and sort by time", () => {
        const a = newGameId(1000);
        const b = newGameId(1000);
        expect(a).not.toBe(b);
        expect(newGameId(2000) > newGameId(1000)).toBe(true);
    });
});
