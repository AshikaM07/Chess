// PGN: Ply's own reader and writer (DESIGN.md, Weeks 8-9; no library).
//
// The reader turns text into games: tags plus SAN tokens with their line
// and column. It skips comments, variations, NAGs, annotation marks and
// "%" lines. It knows no chess: whether the moves are legal is the
// engine's job ("fromsan", see readMoves below), so the rules stay in one
// place.

export interface SanToken {
    san: string;
    line: number;
    col: number;
}

export interface PgnGame {
    /** Tags in the order they appeared. */
    tags: [string, string][];
    moves: SanToken[];
    /** The result token that ended the movetext, or null if there was none. */
    result: string | null;
    /** Line where the game starts (its first tag or move). */
    line: number;
}

export class PgnError extends Error {
    constructor(
        message: string,
        readonly line: number,
        readonly col: number,
    ) {
        super(`Line ${line}, column ${col}: ${message}`);
    }
}

export const RESULTS = ["1-0", "0-1", "1/2-1/2", "*"] as const;
const START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

export const tag = (g: PgnGame, name: string): string | undefined => g.tags.find(([n]) => n === name)?.[1];

/** The position the game starts from: the FEN tag when SetUp is "1" (or the FEN tag alone), else the start position. */
export function startFen(g: PgnGame): string {
    const fen = tag(g, "FEN");
    return fen && tag(g, "SetUp") !== "0" ? fen : START_FEN;
}

/**
 * Reads every game in `text`. Throws a PgnError (with line and column)
 * for text that isn't PGN: an unclosed comment or tag, an unbalanced
 * parenthesis, a character that can't start any token, or a null move.
 */
export function parsePgn(text: string): PgnGame[] {
    const src = text.replace(/^﻿/, "");
    const games: PgnGame[] = [];
    let i = 0;
    let line = 1;
    let col = 1;
    let game: PgnGame | null = null;
    let inMovetext = false;
    let depth = 0;  // variation nesting
    const depthOpen: { line: number; col: number }[] = [];

    const advance = (n: number) => {
        for (let k = 0; k < n; k++) {
            if (src[i] === "\n") {
                line++;
                col = 1;
            } else col++;
            i++;
        }
    };
    const startGame = () => {
        game = { tags: [], moves: [], result: null, line };
        games.push(game);
        inMovetext = false;
    };
    const finishGame = () => {
        game = null;
        inMovetext = false;
    };

    while (i < src.length) {
        const ch = src[i]!;
        // "%" at the start of a line: an escape line, skipped whole.
        if (ch === "%" && col === 1) {
            while (i < src.length && src[i] !== "\n") advance(1);
            continue;
        }
        if (/\s/.test(ch)) {
            advance(1);
            continue;
        }
        if (ch === "{") {
            const at = { line, col };
            const end = src.indexOf("}", i);
            if (end < 0) throw new PgnError("this comment never closes ('}' missing)", at.line, at.col);
            advance(end - i + 1);
            continue;
        }
        if (ch === ";") {
            while (i < src.length && src[i] !== "\n") advance(1);
            continue;
        }
        if (ch === "(") {
            if (!game) throw new PgnError("a variation '(' outside a game", line, col);
            depth++;
            depthOpen.push({ line, col });
            advance(1);
            continue;
        }
        if (ch === ")") {
            if (depth === 0) throw new PgnError("unexpected ')' with no variation open", line, col);
            depth--;
            depthOpen.pop();
            advance(1);
            continue;
        }
        if (ch === "[" && depth === 0) {
            const at = { line, col };
            const m = /^\[\s*([A-Za-z0-9_]+)\s*"((?:[^"\\\n]|\\.)*)"\s*\]/.exec(src.slice(i, i + 4096));
            if (!m) throw new PgnError("a tag must look like [Name \"Value\"]", at.line, at.col);
            if (!game || inMovetext) startGame();
            game!.tags.push([m[1]!, m[2]!.replace(/\\(.)/g, "$1")]);
            advance(m[0].length);
            continue;
        }
        // A word: move number, result, NAG, SAN, or nonsense.
        const m = /^[^\s{}();[\]]+/.exec(src.slice(i, i + 256));
        const word = m ? m[0] : ch;
        const at = { line, col };
        advance(word.length);
        if (depth > 0) continue;  // inside a variation: skipped
        if (/^\$\d+$/.test(word)) continue;  // NAG
        if (/^[!?]+$/.test(word)) continue;  // a stand-alone annotation mark
        const res = word.match(/^(1-0|0-1|1\/2-1\/2|½-½|\*)$/);
        if (res) {
            if (!game) startGame();
            game!.result = res[1] === "½-½" ? "1/2-1/2" : res[1]!;
            finishGame();
            continue;
        }
        // Move numbers, possibly glued to a move ("1.e4", "12...Nf6").
        const num = /^(\d+)(\.+)(.*)$/.exec(word);
        let san = word;
        let sanCol = at.col;
        if (num) {
            if (!num[3]) continue;
            san = num[3];
            sanCol = at.col + num[1]!.length + num[2]!.length;
        } else if (/^\d+$/.test(word)) {
            throw new PgnError(`'${word}' is not a move (a move number needs a '.')`, at.line, at.col);
        }
        if (san === "--" || san === "Z0" || san === "0000") throw new PgnError(`null moves ('${san}') aren't supported`, at.line, sanCol);
        if (!/^[A-Za-z0-9][A-Za-z0-9=+#!?\-.]*$/.test(san)) throw new PgnError(`'${san}' is not a move`, at.line, sanCol);
        if (!game) startGame();
        inMovetext = true;
        game!.moves.push({ san: san.replace(/[!?]+$/, ""), line: at.line, col: sanCol });
    }
    if (depth > 0) {
        const open = depthOpen[depthOpen.length - 1]!;
        throw new PgnError("this variation never closes (')' missing)", open.line, open.col);
    }
    return games.filter((g) => g.tags.length || g.moves.length);
}

/** One game whose moves the engine has read. */
export interface ReadGame {
    tags: [string, string][];
    startFen: string;
    /** The moves as UCI, from the engine. */
    uci: string[];
    /** The moves as written in the PGN (tidied of annotation marks). */
    san: string[];
    result: string;
}

/** The part of the engine the reader needs: set a position and read SAN from it. */
export interface SanReader {
    position(fen: "startpos" | string, moves?: readonly string[]): void;
    fromSan(san: readonly string[]): Promise<{ uci: string[]; error: { index: number; kind: "illegal" | "ambiguous"; san: string } | null }>;
}

/**
 * Has the engine read a game's moves from its start position. Throws a
 * PgnError at the move it can't read: "'Nf9' isn't a legal move for White
 * at move 23" or "'Nd2' is ambiguous for White at move 5: two pieces can
 * make it".
 */
export async function readMoves(engine: SanReader, g: PgnGame): Promise<ReadGame> {
    const fen = startFen(g);
    engine.position(fen === START_FEN ? "startpos" : fen);
    const { uci, error } = await engine.fromSan(g.moves.map((m) => m.san));
    if (error) {
        const tok = g.moves[error.index]!;
        const fields = fen.split(" ");
        const whiteFirst = fields[1] !== "b";
        const ply = error.index + (whiteFirst ? 0 : 1);
        const side = ply % 2 === 0 ? "White" : "Black";
        const moveNo = Number(fields[5] ?? 1) + Math.floor(ply / 2);
        const what = error.kind === "ambiguous" ? `is ambiguous for ${side} at move ${moveNo}: two pieces can make it` : `isn't a legal move for ${side} at move ${moveNo}`;
        throw new PgnError(`'${tok.san}' ${what}`, tok.line, tok.col);
    }
    return { tags: g.tags, startFen: fen, uci, san: g.moves.map((m) => m.san), result: g.result ?? tag(g, "Result") ?? "*" };
}

const ROSTER = ["Event", "Site", "Date", "Round", "White", "Black", "Result"];
const DEFAULTS: Record<string, string> = { Event: "?", Site: "?", Date: "????.??.??", Round: "?", White: "?", Black: "?", Result: "*" };

const escapeTag = (v: string) => v.replace(/\\/g, "\\\\").replace(/"/g, '\\"');

/**
 * Writes one game: the seven standard tags in order (defaults "?" where
 * missing), then any other tags, then SAN movetext with move numbers,
 * wrapped at 80 columns, ending with the result.
 */
export function writePgn(game: { tags: [string, string][]; san: readonly string[]; result: string; startFen?: string }): string {
    const map = new Map(game.tags);
    map.set("Result", game.result);
    const fen = game.startFen && game.startFen !== START_FEN ? game.startFen : null;
    if (fen) {
        map.set("SetUp", "1");
        map.set("FEN", fen);
    }
    const lines: string[] = [];
    for (const name of ROSTER) lines.push(`[${name} "${escapeTag(map.get(name) ?? DEFAULTS[name]!)}"]`);
    for (const [name, value] of map) if (!ROSTER.includes(name)) lines.push(`[${name} "${escapeTag(value)}"]`);

    const fields = (fen ?? START_FEN).split(" ");
    let moveNo = Number(fields[5] ?? 1);
    let white = fields[1] !== "b";
    const words: string[] = [];
    game.san.forEach((s, i) => {
        if (white) words.push(`${moveNo}. ${s}`);
        else if (i === 0) words.push(`${moveNo}... ${s}`);
        else words.push(s);
        if (!white) moveNo++;
        white = !white;
    });
    words.push(game.result);
    const text: string[] = [];
    let current = "";
    for (const w of words) {
        if (current && current.length + 1 + w.length > 80) {
            text.push(current);
            current = w;
        } else current = current ? `${current} ${w}` : w;
    }
    if (current) text.push(current);
    return `${lines.join("\n")}\n\n${text.join("\n")}\n`;
}
