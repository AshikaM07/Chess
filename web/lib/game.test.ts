import { describe, expect, it } from "vitest";
import {
    START_FEN,
    canUndo,
    engineToMove,
    gameReducer,
    humanToMove,
    newGame,
    outcome,
    positionCommand,
    sideToMove,
    type GameAction,
    type GameState,
} from "./game";
import type { GameStatus, LegalMoves } from "./ply-engine";

const answer = (moves: string[], status: GameStatus = "ongoing", check = false): LegalMoves => ({
    status,
    check,
    fen: START_FEN,
    moves,
});

/** Applies actions in order. */
const run = (g: GameState, ...actions: GameAction[]) => actions.reduce(gameReducer, g);

/** The engine's answer for the current position of `g`. */
const legal = (g: GameState, moves: string[], status: GameStatus = "ongoing", check = false): GameAction => ({
    type: "legal",
    epoch: g.epoch,
    ply: g.moves.length,
    legal: answer(moves, status, check),
});

describe("game state", () => {
    it("starts empty, waiting for the engine's first answer", () => {
        const g = newGame("white");
        expect(positionCommand(g)).toBe("position startpos");
        expect(sideToMove(g)).toBe("white");
        expect(humanToMove(g)).toBe(false);  // no answer yet
        const g2 = gameReducer(g, legal(g, ["e2e4", "d2d4"]));
        expect(humanToMove(g2)).toBe(true);
        expect(engineToMove(g2)).toBe(false);
    });

    it("applies only moves listed in the engine's answer", () => {
        let g = newGame("white");
        g = gameReducer(g, legal(g, ["e2e4", "d2d4"]));
        expect(gameReducer(g, { type: "move", uci: "e2e5" })).toBe(g);
        g = gameReducer(g, { type: "move", uci: "e2e4" });
        expect(g.moves).toEqual(["e2e4"]);
        expect(g.legal).toBeNull();  // waiting for the answer for the new position
        expect(positionCommand(g)).toBe("position startpos moves e2e4");
        // No answer yet: no further move is accepted.
        expect(gameReducer(g, { type: "move", uci: "e7e5" })).toBe(g);
        g = gameReducer(g, legal(g, ["e7e5"]));
        expect(engineToMove(g)).toBe(true);
        expect(humanToMove(g)).toBe(false);
    });

    it("ignores answers for another position or an older epoch", () => {
        let g = newGame("white");
        const stale = legal(g, ["e2e4"]);
        g = gameReducer(g, { type: "newGame", humanSide: "white" });
        expect(gameReducer(g, stale)).toBe(g);
        const wrongPly: GameAction = { type: "legal", epoch: g.epoch, ply: 3, legal: answer(["a2a3"]) };
        expect(gameReducer(g, wrongPly)).toBe(g);
    });

    it("checkmate: the side to move loses; the board takes no more moves", () => {
        let g = newGame("black");
        for (const m of ["f2f3", "e7e5", "g2g4"]) g = run(g, legal(g, [m]), { type: "move", uci: m });
        g = run(g, legal(g, ["d8h4"]), { type: "move", uci: "d8h4" });
        g = gameReducer(g, legal(g, [], "checkmate", true));
        expect(outcome(g)).toEqual({ result: "0-1", reason: "checkmate", winner: "black" });
        expect(humanToMove(g)).toBe(false);
        expect(engineToMove(g)).toBe(false);
    });

    it.each(["stalemate", "insufficient", "repetition", "fifty"] as const)("%s is a draw", (status) => {
        let g = newGame("white");
        g = gameReducer(g, legal(g, [], status));
        expect(outcome(g)).toEqual({ result: "1/2-1/2", reason: status, winner: null });
    });

    it("resignation: the human loses, and nothing moves after", () => {
        let g = newGame("white");
        g = run(g, legal(g, ["e2e4"]), { type: "resign" });
        expect(outcome(g)).toEqual({ result: "0-1", reason: "resignation", winner: "black" });
        expect(gameReducer(g, { type: "move", uci: "e2e4" })).toBe(g);
        expect(canUndo(g)).toBe(false);
    });

    it("undo takes back the engine's reply and the human's move", () => {
        let g = newGame("white");
        g = run(g, legal(g, ["e2e4"]), { type: "move", uci: "e2e4" });
        g = run(g, legal(g, ["e7e5"]), { type: "move", uci: "e7e5" });
        g = gameReducer(g, legal(g, ["g1f3"]));
        const epoch = g.epoch;
        g = gameReducer(g, { type: "undo" });
        expect(g.moves).toEqual([]);
        expect(g.epoch).toBe(epoch + 1);
        expect(g.legal).toBeNull();
    });

    it("undo while the engine is thinking takes back just the human's move", () => {
        let g = newGame("white");
        g = run(g, legal(g, ["e2e4"]), { type: "move", uci: "e2e4" });
        g = gameReducer(g, { type: "undo" });
        expect(g.moves).toEqual([]);
    });

    it("as black: the engine moves first, and undo never removes only the engine's move", () => {
        let g = newGame("black");
        expect(canUndo(g)).toBe(false);
        g = gameReducer(g, legal(g, ["e2e4"]));
        expect(engineToMove(g)).toBe(true);
        g = gameReducer(g, { type: "move", uci: "e2e4" });
        g = gameReducer(g, legal(g, ["e7e5"]));
        expect(humanToMove(g)).toBe(true);
        expect(canUndo(g)).toBe(false);
        expect(gameReducer(g, { type: "undo" })).toBe(g);
        g = gameReducer(g, { type: "move", uci: "e7e5" });
        g = run(g, legal(g, ["g1f3"]), { type: "move", uci: "g1f3" });
        g = gameReducer(g, { type: "undo" });
        expect(g.moves).toEqual(["e2e4"]);
        expect(sideToMove(g)).toBe("black");
    });

    it("new game keeps counting epochs and switches sides", () => {
        let g = newGame("white");
        g = run(g, legal(g, ["e2e4"]), { type: "move", uci: "e2e4" });
        const before = g.epoch;
        g = gameReducer(g, { type: "newGame", humanSide: "black" });
        expect(g).toMatchObject({ humanSide: "black", moves: [], legal: null, resigned: null, epoch: before + 1 });
    });
});
