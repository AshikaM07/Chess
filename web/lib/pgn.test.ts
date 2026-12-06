import { describe, expect, it } from "vitest";
import { PgnError, parsePgn, readMoves, startFen, tag, writePgn, type SanReader } from "./pgn";

const sans = (text: string) => parsePgn(text).map((g) => g.moves.map((m) => m.san));

describe("parsePgn", () => {
    it("reads tags (with escapes), moves and the result", () => {
        const [g] = parsePgn('[Event "Casual"]\n[White "A \\"quoted\\" name"]\n[Black "Back\\\\slash"]\n\n1. e4 e5 2. Nf3 1-0\n');
        expect(g!.tags).toEqual([
            ["Event", "Casual"],
            ["White", 'A "quoted" name'],
            ["Black", "Back\\slash"],
        ]);
        expect(g!.moves.map((m) => m.san)).toEqual(["e4", "e5", "Nf3"]);
        expect(g!.result).toBe("1-0");
        expect(tag(g!, "White")).toBe('A "quoted" name');
    });

    it("skips comments, nested variations, NAGs, annotation marks and % lines", () => {
        expect(sans("% escape line\n1. e4 {a (comment) [here]} e5!? (1... c5 (1... e6 2. d4) 2. Nf3) $14 2. Nf3 ; rest of line\nNc6 *")).toEqual([
            ["e4", "e5", "Nf3", "Nc6"],
        ]);
    });

    it("reads glued and black move numbers, results anywhere, a BOM and CRLF", () => {
        expect(sans("﻿1.e4 e5 2.Nf3 Nc6\r\n3.Bb5 *")).toEqual([["e4", "e5", "Nf3", "Nc6", "Bb5"]]);
        expect(sans("12... Nf6 13. Nc3 *")).toEqual([["Nf6", "Nc3"]]);
        expect(parsePgn("1. e4 ½-½")[0]!.result).toBe("1/2-1/2");
    });

    it("splits several games, with or without result tokens", () => {
        const games = parsePgn('[Event "A"]\n\n1. e4 *\n\n[Event "B"]\n\n1. d4\n\n[Event "C"]\n\n1. c4 0-1\n');
        expect(games.map((g) => tag(g, "Event"))).toEqual(["A", "B", "C"]);
        expect(games.map((g) => g.result)).toEqual(["*", null, "0-1"]);
    });

    it("keeps each move's line and column for error messages", () => {
        const [g] = parsePgn("1. e4 e5\n2. Nf3 Nc6\n");
        expect(g!.moves[2]).toEqual({ san: "Nf3", line: 2, col: 4 });
    });

    it("gives clear errors with line and column", () => {
        const err = (text: string) => {
            try {
                parsePgn(text);
            } catch (e) {
                return (e as Error).message;
            }
            return "no error";
        };
        expect(err("1. e4 {never closed\n2. e5")).toBe("Line 1, column 7: this comment never closes ('}' missing)");
        expect(err("1. e4 (1. d4 d5\n2. c4")).toBe("Line 1, column 7: this variation never closes (')' missing)");
        expect(err("1. e4 e5 )")).toBe("Line 1, column 10: unexpected ')' with no variation open");
        expect(err('[Event "open\n1. e4')).toBe('Line 1, column 1: a tag must look like [Name "Value"]');
        expect(err("1. e4 -- 2. d4")).toBe("Line 1, column 7: null moves ('--') aren't supported");
        expect(err("1. e4 12 e5")).toBe("Line 1, column 7: '12' is not a move (a move number needs a '.')");
        expect(err("1. e4 @@ e5")).toBe("Line 1, column 7: '@@' is not a move");
        expect(parsePgn("")).toEqual([]);
        expect(parsePgn("% an escape line, only valid at column 1\n")).toEqual([]);
        expect(err("  % not at column 1")).toBe("Line 1, column 3: '%' is not a move");
    });

    it("start position: the FEN tag (with SetUp 1), else the standard one", () => {
        const [a, b] = parsePgn('[SetUp "1"]\n[FEN "8/8/8/8/8/8/8/K6k w - - 0 1"]\n\n*\n\n[Event "x"]\n\n1. e4 *\n');
        expect(startFen(a!)).toBe("8/8/8/8/8/8/8/K6k w - - 0 1");
        expect(startFen(b!)).toBe("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    });
});

describe("readMoves (through the engine)", () => {
    // A fake engine: reads SAN from a fixed table, errors at "Nf9" or "Nd2".
    const table: Record<string, string> = { e4: "e2e4", e5: "e7e5", Nf3: "g1f3", Nc6: "b8c6", Nf6: "g8f6" };
    const fake = (): SanReader & { positions: string[] } => {
        const positions: string[] = [];
        return {
            positions,
            position: (fen) => void positions.push(fen),
            fromSan: async (san) => {
                const uci: string[] = [];
                for (const [i, s] of san.entries()) {
                    if (s === "Nf9" || s === "Nd2") return { uci, error: { index: i, kind: s === "Nd2" ? "ambiguous" : "illegal", san: s } };
                    uci.push(table[s]!);
                }
                return { uci, error: null };
            },
        };
    };

    it("returns UCI moves, the start position and the result", async () => {
        const e = fake();
        const g = await readMoves(e, parsePgn('[Result "1-0"]\n\n1. e4 e5 2. Nf3 1-0')[0]!);
        expect(g.uci).toEqual(["e2e4", "e7e5", "g1f3"]);
        expect(g.result).toBe("1-0");
        expect(e.positions).toEqual(["startpos"]);
    });

    it("names the move, the side and the move number when the engine can't read a move", async () => {
        await expect(readMoves(fake(), parsePgn("1. e4 e5\n2. Nf3 Nc6 3. Nf9")[0]!)).rejects.toThrow(
            "Line 2, column 15: 'Nf9' isn't a legal move for White at move 3",
        );
        await expect(readMoves(fake(), parsePgn("1. e4 e5 2. Nd2")[0]!)).rejects.toThrow(
            "Line 1, column 13: 'Nd2' is ambiguous for White at move 2: two pieces can make it",
        );
        // From a FEN with Black to move, at move 30.
        const fen = '[SetUp "1"]\n[FEN "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 30"]\n\n30... e5 31. Nf9 *';
        await expect(readMoves(fake(), parsePgn(fen)[0]!)).rejects.toThrow("'Nf9' isn't a legal move for White at move 31");
    });

    it("errors are PgnErrors with a line and column", async () => {
        const e = await readMoves(fake(), parsePgn("1. Nf9")[0]!).catch((x: unknown) => x);
        expect(e).toBeInstanceOf(PgnError);
        expect((e as PgnError).line).toBe(1);
        expect((e as PgnError).col).toBe(4);
    });
});

describe("writePgn", () => {
    it("writes the seven-tag roster in order, other tags after, escaped values", () => {
        const text = writePgn({
            tags: [
                ["White", "You"],
                ["TimeControl", "180+2"],
                ["Black", 'Ply "Max"'],
                ["Event", "Casual game"],
            ],
            san: ["e4", "e5", "Nf3"],
            result: "*",
        });
        expect(text).toBe(
            '[Event "Casual game"]\n[Site "?"]\n[Date "????.??.??"]\n[Round "?"]\n[White "You"]\n[Black "Ply \\"Max\\""]\n[Result "*"]\n[TimeControl "180+2"]\n\n1. e4 e5 2. Nf3 *\n',
        );
    });

    it("wraps movetext at 80 columns and numbers a black-first game from its FEN", () => {
        const many = Array.from({ length: 60 }, (_, i) => (i % 2 ? "Nf6" : "Nf3"));
        const lines = writePgn({ tags: [], san: many, result: "1/2-1/2" }).split("\n\n")[1]!.trim().split("\n");
        expect(lines.every((l) => l.length <= 80)).toBe(true);
        expect(lines.at(-1)!.endsWith("1/2-1/2")).toBe(true);
        const black = writePgn({ tags: [], san: ["e5", "Nf3"], result: "*", startFen: "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 7" });
        expect(black).toContain('[SetUp "1"]\n[FEN "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 7"]');
        expect(black.endsWith("7... e5 8. Nf3 *\n")).toBe(true);
    });

    it("what it writes reads back the same", () => {
        const text = writePgn({ tags: [["White", 'A "b" \\ c']], san: ["e4", "e5", "Nf3", "Nc6"], result: "1-0" });
        const [g] = parsePgn(text);
        expect(tag(g!, "White")).toBe('A "b" \\ c');
        expect(g!.moves.map((m) => m.san)).toEqual(["e4", "e5", "Nf3", "Nc6"]);
        expect(g!.result).toBe("1-0");
    });
});
