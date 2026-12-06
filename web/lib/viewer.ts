// Getting a PGN game ready to view (DESIGN.md, Weeks 8-9): the engine
// reads its moves (readMoves / fromsan), then gives every position's FEN
// and check flag. No rules in the app.
import type { LegalMoves } from "./ply-engine";
import { readMoves, type PgnGame, type ReadGame, type SanReader } from "./pgn";

export interface ViewGame extends ReadGame {
    /** fens[i]: the position after i moves (fens[0] is the start). */
    fens: string[];
    /** checks[i]: the side to move is in check there. */
    checks: boolean[];
}

export interface PositionReader extends SanReader {
    legalMoves(): Promise<LegalMoves>;
}

const START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

/** Reads a game's moves and every position through the engine: one batch of position + legalmoves pairs. */
export async function prepareGame(engine: PositionReader, g: PgnGame): Promise<ViewGame> {
    const read = await readMoves(engine, g);
    const from = read.startFen === START ? "startpos" : read.startFen;
    const answers: Promise<LegalMoves>[] = [];
    for (let i = 0; i <= read.uci.length; i++) {
        engine.position(from, read.uci.slice(0, i));
        answers.push(engine.legalMoves());
    }
    const all = await Promise.all(answers);
    return { ...read, fens: all.map((a) => a.fen), checks: all.map((a) => a.check) };
}

/** Whose side "You" played in a game from Ply (White / Black tags), for the board's orientation. */
export function yourSide(tags: [string, string][]): "white" | "black" {
    const black = tags.find(([n]) => n === "Black")?.[1];
    return black === "You" ? "black" : "white";
}

/** "12… Qd7" / "13. Nd5" for the move that led to position `ply` (1-based), from the start FEN's move number. */
export function moveLabel(g: { san: string[]; startFen: string }, ply: number): string {
    if (ply <= 0) return "Start";
    const fields = g.startFen.split(" ");
    const blackFirst = fields[1] === "b";
    const idx = ply - 1 + (blackFirst ? 1 : 0);
    const no = Number(fields[5] ?? 1) + Math.floor(idx / 2);
    return `${no}${idx % 2 ? "…" : "."} ${g.san[ply - 1] ?? ""}`;
}
