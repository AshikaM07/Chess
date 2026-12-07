// Game state for the play page (DESIGN.md, "The board and the play page").
// No chess rules here: the moves played are UCI strings, and everything
// about the position (legal moves, check, game end, FEN) comes from the
// engine's "legalmoves" answer. A move is applied only if it is in the
// last answer.
import { previewFen } from "./board";
import type { GameStatus, LegalMoves } from "./ply-engine";

export type Side = "white" | "black";

export interface GameState {
    /** Bumped by new game and undo: answers for an older epoch are stale. */
    epoch: number;
    humanSide: Side;
    /** Moves from the start position, in UCI. */
    moves: string[];
    /** The engine's answer for the current position, or null while waiting for it. */
    legal: LegalMoves | null;
    /** fens[ply]: the engine's FEN for the position after `ply` moves, once answered. */
    fens: string[];
    /** checks[ply]: whether the side to move was in check there (for viewing past positions). */
    checks: boolean[];
    /** san[i]: move i in SAN, from the engine ("san"), once answered. */
    san: string[];
    resigned: Side | null;
    /** The side whose clock ran out (clock games). */
    flagged: Side | null;
}

export type GameAction =
    | { type: "newGame"; humanSide: Side }
    /** The engine's legalmoves answer for the position after `ply` moves of `epoch`. */
    | { type: "legal"; epoch: number; ply: number; legal: LegalMoves }
    /**
     * A move by either side; ignored unless legal in the current answer. The
     * engine's moves carry the epoch and ply they were searched for, so a
     * bestmove that arrives after an undo or a new game is dropped.
     */
    | { type: "move"; uci: string; epoch?: number; ply?: number }
    /** The engine's SAN for move `ply` (0-based) of `epoch`. */
    | { type: "san"; epoch: number; ply: number; san: string }
    | { type: "undo" }
    | { type: "resign" }
    /** `side`'s clock ran out. */
    | { type: "flag"; side: Side }
    /** Resume a saved game: its moves and engine answers, with a fresh epoch (the position is asked for again). */
    | { type: "restore"; state: GameState };

export type Result = "1-0" | "0-1" | "1/2-1/2";

export interface Outcome {
    result: Result;
    reason: Exclude<GameStatus, "ongoing"> | "resignation" | "timeout";
    winner: Side | null;
}

export const START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

export function newGame(humanSide: Side = "white", epoch = 0): GameState {
    return { epoch, humanSide, moves: [], legal: null, fens: [START_FEN], checks: [false], san: [], resigned: null, flagged: null };
}

export const other = (s: Side): Side => (s === "white" ? "black" : "white");

/** Whose move it is: the game always starts from the start position. */
export const sideToMove = (g: GameState): Side => (g.moves.length % 2 === 0 ? "white" : "black");

/** The "position" command for the current position. */
export const positionCommand = (g: GameState): string =>
    g.moves.length ? `position startpos moves ${g.moves.join(" ")}` : "position startpos";

/**
 * The position to draw: the engine's FEN, or while its answer for a new
 * move is on the way, the previous FEN with the moved piece moved (see
 * previewFen; a castling rook or an en-passant capture catches up when
 * the answer arrives, a few ms later).
 */
export function displayFen(g: GameState): string {
    const known = g.fens[g.moves.length];
    if (known) return known;
    const before = g.fens[g.moves.length - 1] ?? START_FEN;
    const last = g.moves.at(-1);
    return last ? previewFen(before, last) : before;
}

export function outcome(g: GameState): Outcome | null {
    if (g.resigned) {
        const winner = other(g.resigned);
        return { result: winner === "white" ? "1-0" : "0-1", reason: "resignation", winner };
    }
    if (g.flagged) {
        // A loss on time; insufficient mating material for the other side
        // is not special-cased (DESIGN.md).
        const winner = other(g.flagged);
        return { result: winner === "white" ? "1-0" : "0-1", reason: "timeout", winner };
    }
    const status = g.legal?.status;
    if (!status || status === "ongoing") return null;
    if (status === "checkmate") {
        const winner = other(sideToMove(g));
        return { result: winner === "white" ? "1-0" : "0-1", reason: status, winner };
    }
    return { result: "1/2-1/2", reason: status, winner: null };
}

/** The human may move: it's their turn, the engine's answer is in, and the game is on. */
export const humanToMove = (g: GameState): boolean =>
    g.legal !== null && sideToMove(g) === g.humanSide && outcome(g) === null;

/** The engine should search: its turn, the answer is in, and the game is on. */
export const engineToMove = (g: GameState): boolean =>
    g.legal !== null && sideToMove(g) !== g.humanSide && outcome(g) === null;

/** True once every move's SAN has come back from the engine (so the game can be written as PGN). */
export const canExport = (g: GameState): boolean => g.san.length === g.moves.length && g.moves.every((_, i) => !!g.san[i]);

/** Undo is possible once the human has made a move and nobody has resigned or lost on time. */
export const canUndo = (g: GameState): boolean =>
    g.resigned === null &&
    g.flagged === null && g.moves.some((_, i) => (i % 2 === 0 ? "white" : "black") === g.humanSide);

export function gameReducer(g: GameState, a: GameAction): GameState {
    switch (a.type) {
        case "newGame":
            return newGame(a.humanSide, g.epoch + 1);
        case "legal":
            if (a.epoch !== g.epoch || a.ply !== g.moves.length) return g;  // stale
            return { ...g, legal: a.legal, fens: [...g.fens.slice(0, a.ply), a.legal.fen], checks: [...g.checks.slice(0, a.ply), a.legal.check] };
        case "move":
            if (a.epoch !== undefined && a.epoch !== g.epoch) return g;
            if (a.ply !== undefined && a.ply !== g.moves.length) return g;
            if (!g.legal || outcome(g) || !g.legal.moves.includes(a.uci)) return g;
            return { ...g, moves: [...g.moves, a.uci], legal: null };
        case "san": {
            if (a.epoch !== g.epoch || a.ply >= g.moves.length || !a.san) return g;
            const san = [...g.san];
            san[a.ply] = a.san;
            return { ...g, san };
        }
        case "undo": {
            if (!canUndo(g)) return g;
            // Take back moves until the human's last move is gone: one move
            // if the engine hasn't answered it yet, two if it has.
            const moves = [...g.moves];
            while (moves.length) {
                const mover: Side = (moves.length - 1) % 2 === 0 ? "white" : "black";
                moves.pop();
                if (mover === g.humanSide) break;
            }
            return { ...g, epoch: g.epoch + 1, moves, legal: null, fens: g.fens.slice(0, moves.length + 1), checks: g.checks.slice(0, moves.length + 1), san: g.san.slice(0, moves.length) };
        }
        case "resign":
            if (outcome(g)) return g;
            return { ...g, resigned: g.humanSide };
        case "flag":
            if (outcome(g)) return g;
            return { ...g, flagged: a.side };
        case "restore":
            return { ...a.state, epoch: Math.max(g.epoch, a.state.epoch) + 1, legal: null };
    }
}
