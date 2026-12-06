// Pure helpers for the board component: reading a FEN's piece placement
// and mapping squares to screen positions. No chess rules: what may move
// where comes from the engine (legalmoves).
import type { Side } from "./game";

/** A square name, "a1".."h8". */
export type Square = string;

export type PieceCode = "P" | "N" | "B" | "R" | "Q" | "K" | "p" | "n" | "b" | "r" | "q" | "k";

export interface Piece {
    color: Side;
    /** Upper-case letter: P N B R Q K. */
    type: "P" | "N" | "B" | "R" | "Q" | "K";
}

export const FILES = "abcdefgh";

export const pieceOf = (code: PieceCode): Piece => ({
    color: code === code.toUpperCase() ? "white" : "black",
    type: code.toUpperCase() as Piece["type"],
});

/** Square -> piece code, from the FEN's first field. */
export function placement(fen: string): Map<Square, PieceCode> {
    const out = new Map<Square, PieceCode>();
    const ranks = (fen.split(" ")[0] ?? "").split("/");
    ranks.forEach((row, i) => {
        let file = 0;
        for (const ch of row) {
            if (/\d/.test(ch)) file += Number(ch);
            else {
                out.set(`${FILES[file]}${8 - i}`, ch as PieceCode);
                file++;
            }
        }
    });
    return out;
}

export const sideToMoveOf = (fen: string): Side => (fen.split(" ")[1] === "b" ? "black" : "white");

/** The square shown at screen row `row` (0 = top) and column `col` (0 = left). */
export function squareAt(row: number, col: number, orientation: Side): Square {
    return orientation === "white" ? `${FILES[col]}${8 - row}` : `${FILES[7 - col]}${row + 1}`;
}

/** Screen row and column of `sq` (inverse of squareAt). */
export function screenOf(sq: Square, orientation: Side): { row: number; col: number } {
    const file = FILES.indexOf(sq[0]!);
    const rank = Number(sq[1]);
    return orientation === "white" ? { row: 8 - rank, col: file } : { row: rank - 1, col: 7 - file };
}

export const isLight = (sq: Square): boolean => (FILES.indexOf(sq[0]!) + Number(sq[1])) % 2 === 0;

/** The square of `side`'s king, if there is one on the board. */
export function kingSquare(pieces: Map<Square, PieceCode>, side: Side): Square | null {
    const k = side === "white" ? "K" : "k";
    for (const [sq, code] of pieces) if (code === k) return sq;
    return null;
}

/** Legal moves from `from`, grouped by target: to-square -> UCI moves (several when promoting). */
export function targetsFrom(legalMoves: readonly string[], from: Square): Map<Square, string[]> {
    const out = new Map<Square, string[]>();
    for (const m of legalMoves) {
        if (m.slice(0, 2) !== from) continue;
        const to = m.slice(2, 4);
        out.set(to, [...(out.get(to) ?? []), m]);
    }
    return out;
}

/** Squares that have at least one legal move from them. */
export const movableSquares = (legalMoves: readonly string[]): Set<Square> => new Set(legalMoves.map((m) => m.slice(0, 2)));

const NAMES: Record<Piece["type"], string> = { P: "pawn", N: "knight", B: "bishop", R: "rook", Q: "queen", K: "king" };
export const pieceName = (p: Piece): string => `${p.color} ${NAMES[p.type]}`;
