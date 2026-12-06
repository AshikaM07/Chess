// The PGN reader and writer against the test corpus (test/pgn-corpus/,
// see its README) with the real WASM engine: every game is read, checked
// move for move against chess.js's PGN loader, and written and read back.
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { Chess } from "chess.js";
import { afterAll, describe, expect, it } from "vitest";
import { PlyEngine } from "../lib/ply-engine";
import { parsePgn, readMoves, tag, writePgn } from "../lib/pgn";
import { engineBuilt, nodeWorker } from "./node-worker";

const corpus = (name: string) => readFileSync(fileURLToPath(new URL(`./pgn-corpus/${name}`, import.meta.url)), "utf8");
/** The corpus files' games as separate texts (for chess.js, which loads one game at a time). */
const gameTexts = (text: string) => text.split(/\r?\n(?=\[Event )/).filter((t) => t.trim());

describe.skipIf(!engineBuilt)("PGN corpus", () => {
    const engine = engineBuilt ? new PlyEngine(nodeWorker()) : (null as unknown as PlyEngine);
    afterAll(() => engine?.quit());

    async function check(file: string) {
        const text = corpus(file);
        const t0 = performance.now();
        const games = parsePgn(text);
        const read = [];
        for (const g of games) read.push(await readMoves(engine, g));
        const ms = performance.now() - t0;

        const texts = gameTexts(text);
        expect(games.length).toBe(texts.length);
        const differences: string[] = [];
        let roundTrips = 0;
        for (const [i, g] of read.entries()) {
            // chess.js reads the same game to the same moves.
            const c = new Chess();
            c.loadPgn(texts[i]!);
            const theirs = c.history({ verbose: true }).map((m) => m.from + m.to + (m.promotion ?? ""));
            if (theirs.join(" ") !== g.uci.join(" ")) differences.push(`${file} game ${i + 1} (${tag(games[i]!, "Site") ?? ""})`);
            // Written by us and read again: the same moves.
            engine.position(g.startFen.startsWith("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq -") ? "startpos" : g.startFen);
            const san = await engine.san(g.uci);
            const again = await readMoves(engine, parsePgn(writePgn({ tags: g.tags, san, result: g.result, startFen: g.startFen }))[0]!);
            if (again.uci.join(" ") === g.uci.join(" ")) roundTrips++;
        }
        const plies = read.reduce((n, g) => n + g.uci.length, 0);
        console.log(`${file}: ${games.length} games, ${plies} moves, read and checked by the engine in ${Math.round(ms)} ms; chess.js differences ${differences.length}; round trips ${roundTrips}/${games.length}`);
        expect(differences).toEqual([]);
        expect(roundTrips).toBe(games.length);
        return { games: games.length, ms };
    }

    it("Lichess sample (2,000 games, CC0)", { timeout: 300000 }, async () => {
        await engine.init();
        const { games } = await check("lichess-2013-01-sample.pgn");
        expect(games).toBe(2000);
    });

    it("our own engine games (200, FEN starts and engine comments)", { timeout: 300000 }, async () => {
        const { games } = await check("own-games-sample.pgn");
        expect(games).toBe(200);
    });

    it("the tricky cases read to the expected moves", { timeout: 60000 }, async () => {
        const games = parsePgn(corpus("tricky.pgn"));
        const read = [];
        for (const g of games) read.push(await readMoves(engine, g));
        expect(read.map((g) => g.uci.join(" "))).toEqual([
            "e2e4 e7e5 g1f3 b8c6 f1b5 a7a6 b5a4 g8f6 e1g1 f8e7 f1e1 b7b5 a4b3 d7d6 c2c3 e8g8",
            "d2d4 d7d5 c2c4 d5c4 e2e3 b7b5 a2a4 c7c6 a4b5 c6b5 d1f3 b8c6 f3c6 c8d7 c6a8 d8a8 c1d2 e7e5 b1c3 g8f6 g1f3 e5e4 f3e5 f8d6 e5d7 f6d7 f1e2 e8g8",
            "b7b8q e8d7 b8b5 d7e6 e1g1 a2a1n g1g2",
            "e7e5 g1f3 b8c6",
            "e2e4 e7e5 g1f3 b8c6",
        ]);
        expect(read.map((g) => g.result)).toEqual(["1-0", "*", "*", "0-1", "*"]);
        expect(tag(games[0]!, "White")).toBe('A "quoted" name');
        expect(tag(games[0]!, "Black")).toBe("Back\\slash");
    });

    it("a bad move in a real game names its line, column, side and move number", async () => {
        const text = corpus("lichess-2013-01-sample.pgn").split(/\r?\n(?=\[Event )/)[0]!.replace(" 3. ", " 3. Ke5 ");
        const g = parsePgn(text)[0]!;
        await expect(readMoves(engine, g)).rejects.toThrow(/Line \d+, column \d+: 'Ke5' isn't a legal move for White at move 3/);
    });
});
