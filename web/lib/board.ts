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
            else if (!/[pnbrqkPNBRQK]/.test(ch)) file++;  // not a piece: skipped (a bad FEN never crashes the board)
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

/** The FEN placement field for a square -> piece map. */
export function placementField(pieces: Map<Square, PieceCode>): string {
    const rows: string[] = [];
    for (let rank = 8; rank >= 1; rank--) {
        let row = "";
        let empty = 0;
        for (const f of FILES) {
            const code = pieces.get(`${f}${rank}`);
            if (!code) empty++;
            else {
                row += (empty || "") + code;
                empty = 0;
            }
        }
        rows.push(row + (empty || ""));
    }
    return rows.join("/");
}

/**
 * A display-only guess at the position after `uci`, shown for the few ms
 * until the engine's answer arrives: the piece moves (and promotes), the
 * side to move flips. No rules: castling's rook and an en-passant capture
 * are not moved; the engine's FEN replaces this one.
 */
export function previewFen(fen: string, uci: string): string {
    const pieces = placement(fen);
    const from = uci.slice(0, 2);
    const code = pieces.get(from);
    if (!code) return fen;
    pieces.delete(from);
    const promo = uci[4];
    const placed = (promo ? (code === code.toUpperCase() ? promo.toUpperCase() : promo) : code) as PieceCode;
    pieces.set(uci.slice(2, 4), placed);
    const fields = fen.split(" ");
    fields[0] = placementField(pieces);
    fields[1] = fields[1] === "w" ? "b" : "w";
    return fields.join(" ");
}

const VALUE: Record<string, number> = { p: 1, n: 3, b: 3, r: 5, q: 9, k: 0 };
const FULL: Record<string, number> = { p: 8, n: 2, b: 2, r: 2, q: 1 };

/**
 * Captured pieces and the material lead, counted from the placement alone
 * (pieces missing from a full set; display only, as in the design's player
 * bars). byWhite: Black's pieces White has taken, as FEN letters.
 */
export function capturedPieces(fen: string): { byWhite: string; byBlack: string; lead: number } {
    const count: Record<string, number> = {};
    for (const code of placement(fen).values()) count[code] = (count[code] ?? 0) + 1;
    const missing = (lower: boolean) =>
        Object.keys(FULL)
            .map((k) => (lower ? k : k.toUpperCase()).repeat(Math.max(0, FULL[k]! - (count[lower ? k : k.toUpperCase()] ?? 0))))
            .join("");
    const material = (upper: boolean) =>
        Object.entries(count).reduce((sum, [code, n]) => ((code === code.toUpperCase()) === upper ? sum + VALUE[code.toLowerCase()]! * n : sum), 0);
    return { byWhite: missing(true), byBlack: missing(false), lead: material(true) - material(false) };
}
