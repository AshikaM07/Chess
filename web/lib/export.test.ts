import { describe, expect, it } from "vitest";
import { START_FEN, gameReducer, newGame, type GameAction, type GameState } from "./game";
import { canExport, gamePgn, pgnFileName, savedRecord } from "./export";
import { parsePgn, tag } from "./pgn";

const legal = (g: GameState, moves: string[], status: "ongoing" | "checkmate" = "ongoing"): GameAction => ({
    type: "legal",
    epoch: g.epoch,
    ply: g.moves.length,
    legal: { status, check: status === "checkmate", fen: START_FEN, moves },
});

function foolsMate(): GameState {
    let g = newGame("black");
    const moves: [string, string][] = [["f2f3", "f3"], ["e7e5", "e5"], ["g2g4", "g4"], ["d8h4", "Qh4#"]];
    moves.forEach(([uci, san], i) => {
        g = gameReducer(g, legal(g, [uci]));
        g = gameReducer(g, { type: "move", uci });
        g = gameReducer(g, { type: "san", epoch: g.epoch, ply: i, san });
    });
    return gameReducer(g, legal(g, [], "checkmate"));
}

describe("export", () => {
    const date = new Date(2026, 11, 6, 19, 5);

    it("writes the game with the roster, Termination and PlyCount, and reads back", () => {
        const g = foolsMate();
        expect(canExport(g)).toBe(true);
        const text = gamePgn(g, { strength: "hard", moveTimeMs: 1500, clock: null }, date);
        expect(text).toContain('[Event "Casual game"]\n[Site "Ply"]\n[Date "2026.12.06"]\n[Round "-"]\n[White "Ply (Hard)"]\n[Black "You"]\n[Result "0-1"]');
        expect(text).toContain('[Termination "normal"]\n[PlyCount "4"]');
        expect(text.trim().endsWith("1. f3 e5 2. g4 Qh4# 0-1")).toBe(true);
        const [back] = parsePgn(text);
        expect(back!.moves.map((m) => m.san)).toEqual(["f3", "e5", "g4", "Qh4#"]);
        expect(tag(back!, "Result")).toBe("0-1");
    });

    it("a clock game gets TimeControl in seconds; a game still going ends with *", () => {
        let g = newGame("white");
        g = gameReducer(g, legal(g, ["e2e4"]));
        g = gameReducer(g, { type: "move", uci: "e2e4" });
        expect(canExport(g)).toBe(false);  // the SAN hasn't come back yet
        g = gameReducer(g, { type: "san", epoch: g.epoch, ply: 0, san: "e4" });
        const text = gamePgn(g, { strength: "max", moveTimeMs: 1500, clock: "3+2" }, date);
        expect(text).toContain('[White "You"]\n[Black "Ply (Max)"]\n[Result "*"]\n[TimeControl "180+2"]\n[PlyCount "1"]');
        expect(text).not.toContain("Termination");
        expect(text.trim().endsWith("1. e4 *")).toBe(true);
    });

    it("a finished game becomes a saved record from your side; a game still going doesn't", () => {
        const rec = savedRecord(foolsMate(), { strength: "medium", moveTimeMs: 1500, clock: null }, date, 5000)!;
        expect(rec).toMatchObject({ savedAt: 5000, result: "0-1", reason: "checkmate", yours: "win", humanSide: "black", strength: "Medium", clock: null, plies: 4 });
        expect(rec.pgn).toContain("Qh4# 0-1");
        expect(savedRecord(newGame("white"), { strength: "medium", moveTimeMs: 1500, clock: null }, date)).toBeNull();
    });

    it("names files by date and time", () => {
        expect(pgnFileName(date)).toBe("ply-2026-12-06-1905.pgn");
    });
});
