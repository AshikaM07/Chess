import { describe, expect, it } from "vitest";
import {
    START_FEN,
    canUndo,
    displayFen,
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

const answer = (moves: string[], status: GameStatus = "ongoing", check = false, fen = START_FEN): LegalMoves => ({
    status,
    check,
    fen,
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

describe("engine moves and the board's FEN", () => {
    it("drops an engine move searched for an older epoch or ply", () => {
        let g = newGame("white");
        g = run(g, legal(g, ["e2e4"]), { type: "move", uci: "e2e4" });
        g = gameReducer(g, legal(g, ["e7e5"]));
        const searchedAt = { epoch: g.epoch, ply: g.moves.length };
        const undone = gameReducer(g, { type: "undo" });
        const late = gameReducer(undone, { type: "move", uci: "e7e5", ...searchedAt });
        expect(late).toBe(undone);
        expect(gameReducer(g, { type: "move", uci: "e7e5", ...searchedAt }).moves).toEqual(["e2e4", "e7e5"]);
        expect(gameReducer(g, { type: "move", uci: "e7e5", epoch: g.epoch, ply: 0 })).toBe(g);
    });

    it("shows the engine's FEN, a preview while waiting, and the earlier FEN after undo", () => {
        const afterE4 = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1";
        let g = newGame("white");
        expect(displayFen(g)).toBe(START_FEN);
        g = gameReducer(g, legal(g, ["e2e4"]));
        g = gameReducer(g, { type: "move", uci: "e2e4" });
        expect(displayFen(g)).toBe("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1");  // preview
        g = gameReducer(g, { type: "legal", epoch: g.epoch, ply: 1, legal: answer(["e7e5"], "ongoing", false, afterE4) });
        expect(displayFen(g)).toBe(afterE4);
        g = gameReducer(g, { type: "undo" });
        expect(displayFen(g)).toBe(START_FEN);
        expect(g.fens).toEqual([START_FEN]);
    });
});

describe("SAN of the moves played", () => {
    it("stores the engine's SAN per move, drops stale answers, and undo trims it", () => {
        let g = newGame("white");
        g = run(g, legal(g, ["e2e4"]), { type: "move", uci: "e2e4" });
        g = gameReducer(g, { type: "san", epoch: g.epoch, ply: 0, san: "e4" });
        expect(g.san).toEqual(["e4"]);
        expect(gameReducer(g, { type: "san", epoch: g.epoch + 1, ply: 0, san: "x" })).toBe(g);
        expect(gameReducer(g, { type: "san", epoch: g.epoch, ply: 1, san: "x" })).toBe(g);  // no such move yet
        g = gameReducer(g, legal(g, ["e7e5"]));
        g = gameReducer(g, { type: "move", uci: "e7e5" });
        g = gameReducer(g, { type: "san", epoch: g.epoch, ply: 1, san: "e5" });
        g = gameReducer(g, legal(g, ["g1f3"]));
        g = gameReducer(g, { type: "undo" });
        expect(g.san).toEqual([]);
    });
});

describe("loss on time", () => {
    it("the flagged side loses; no moves after; a finished game can't flag", () => {
        let g = newGame("white");
        g = gameReducer(g, legal(g, ["e2e4"]));
        g = gameReducer(g, { type: "flag", side: "white" });
        expect(outcome(g)).toEqual({ result: "0-1", reason: "timeout", winner: "black" });
        expect(gameReducer(g, { type: "move", uci: "e2e4" })).toBe(g);
        expect(gameReducer(g, { type: "flag", side: "black" })).toBe(g);
        expect(canUndo(g)).toBe(false);
    });
});
