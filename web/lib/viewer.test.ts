import { describe, expect, it } from "vitest";
import { parsePgn } from "./pgn";
import type { LegalMoves } from "./ply-engine";
import { moveLabel, prepareGame, yourSide, type PositionReader } from "./viewer";

describe("viewer", () => {
    it("asks the engine for every position after reading the moves", async () => {
        const sent: string[] = [];
        let pos = "";
        const engine: PositionReader = {
            position: (fen, moves = []) => {
                pos = `${fen} ${moves.join(" ")}`.trim();
                sent.push(pos);
            },
            fromSan: async () => ({ uci: ["e2e4", "e7e5"], error: null }),
            legalMoves: async (): Promise<LegalMoves> => ({ status: "ongoing", check: pos.endsWith("e7e5"), fen: `fen(${pos})`, moves: [] }),
        };
        const g = await prepareGame(engine, parsePgn("1. e4 e5 *")[0]!);
        expect(g.uci).toEqual(["e2e4", "e7e5"]);
        expect(g.fens).toEqual(["fen(startpos)", "fen(startpos e2e4)", "fen(startpos e2e4 e7e5)"]);
        expect(g.checks).toEqual([false, false, true]);
    });

    it("labels moves from the start FEN's move number; finds your side", () => {
        const g = { san: ["e4", "e5", "Nf3"], startFen: "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1" };
        expect(moveLabel(g, 0)).toBe("Start");
        expect(moveLabel(g, 1)).toBe("1. e4");
        expect(moveLabel(g, 2)).toBe("1… e5");
        expect(moveLabel({ san: ["e5", "Nf3"], startFen: "8/8/8/8/8/8/8/K6k b - - 0 12" }, 2)).toBe("13. Nf3");
        expect(yourSide([["White", "Ply (Medium)"], ["Black", "You"]])).toBe("black");
        expect(yourSide([["White", "Carlsen"], ["Black", "Nakamura"]])).toBe("white");
    });
});
