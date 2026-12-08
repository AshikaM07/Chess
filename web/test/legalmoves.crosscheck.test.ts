// Cross-checks the engine's "legalmoves" (the app's only chess rules) and
// "san" (its notation: every game's moves, compared with chess.js's SAN)
// against chess.js, on the bench positions and on positions from seeded
// random games. chess.js is a devDependency used only here: it must never
// ship in the app (CI checks the build; ESLint forbids importing it outside
// tests).
//
// What is compared, per position:
// - the legal moves, as sets of UCI strings;
// - check;
// - the status: checkmate / stalemate, else the first of insufficient
//   material, threefold repetition and the 50-move rule that holds (the
//   engine's order of precedence);
// - the FEN. chess.js writes an en-passant square only when a legal
//   en-passant capture exists; the engine writes it after every double
//   push, so the engine's is compared only when chess.js writes one.
//
// One documented difference (DESIGN.md) is counted, not failed:
// chess.js also calls K + several same-coloured bishops insufficient; the
// engine only K+B v K+B. A second possible one fails the test, to be
// looked at by hand: chess.js counts an en-passant square for repetition
// when an enemy pawn stands beside the pushed pawn, even if the capture
// is illegal (pinned); the engine, like FIDE, only when it is legal.
// Any other difference fails the test.
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { Chess, type Move } from "chess.js";
import { afterAll, describe, expect, it } from "vitest";
import { PlyEngine, type GameStatus, type LegalMoves } from "../lib/ply-engine";
import { engineBuilt, nodeWorker } from "./node-worker";

const GAMES = Number(process.env.PLY_CROSSCHECK_GAMES ?? 60);
const MAX_PLIES = 400;

// Deterministic: the same games every run (mulberry32).
function rng(seed: number) {
    return () => {
        seed = (seed + 0x6d2b79f5) | 0;
        let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
        t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

const uciOf = (m: Move) => m.from + m.to + (m.promotion ?? "");

function expectedStatus(c: Chess): GameStatus {
    if (c.isCheckmate()) return "checkmate";
    if (c.isStalemate()) return "stalemate";
    if (c.isInsufficientMaterial()) return "insufficient";
    if (c.isThreefoldRepetition()) return "repetition";
    if (c.isDrawByFiftyMoves()) return "fifty";
    return "ongoing";
}

// chess.js-insufficient but not engine-insufficient: only bishops besides
// the kings, all on one colour, more than one per side somewhere.
function manySameColourBishops(c: Chess): boolean {
    const squares = c.board().flat().filter((p) => p !== null);
    const others = squares.filter((p) => p.type !== "k");
    if (!others.every((p) => p.type === "b")) return false;
    const colours = new Set(others.map((p) => (p.square.charCodeAt(0) + Number(p.square[1])) % 2));
    return colours.size === 1 && others.length > 2;
}

type Tally = { positions: number; mismatches: string[]; bishopsCase: number };

function compare(c: Chess, lm: LegalMoves, where: string, tally: Tally): void {
    tally.positions++;
    const fail = (what: string) => tally.mismatches.push(`${where}: ${what} (fen ${c.fen()})`);
    const legal = c.moves({ verbose: true });
    const want = expectedStatus(c);

    if (lm.check !== c.isCheck()) fail(`check: engine ${lm.check}, chess.js ${c.isCheck()}`);

    if (lm.status !== want) {
        if (want === "insufficient" && lm.status === "ongoing" && manySameColourBishops(c)) tally.bishopsCase++;
        else fail(`status: engine ${lm.status}, chess.js ${want}`);
        return;
    }
    if (lm.status === "ongoing") {
        const a = [...lm.moves].sort().join(" ");
        const b = legal.map(uciOf).sort().join(" ");
        if (a !== b) fail(`moves: engine [${a}] chess.js [${b}]`);
    } else if (lm.moves.length !== 0) fail(`moves listed for a finished game: ${lm.moves.join(" ")}`);

    const [e, j] = [lm.fen.split(" "), c.fen().split(" ")];
    const epOk = j[3] === "-" ? !legal.some((m) => m.isEnPassant()) : e[3] === j[3];
    if (e[0] !== j[0] || e[1] !== j[1] || e[2] !== j[2] || !epOk || e[4] !== j[4] || e[5] !== j[5]) {
        fail(`fen: engine "${lm.fen}"`);
    }
}

function benchFens(): string[] {
    const src = readFileSync(fileURLToPath(new URL("../../engine/src/bench_positions.h", import.meta.url)), "utf8");
    return [...src.matchAll(/"([pnbrqkPNBRQK1-8/]+ [wb] [KQkq-]+ [a-h1-8-]+ \d+ \d+)"/g)].map((m) => m[1]!);
}

describe.skipIf(!engineBuilt)("legalmoves vs chess.js", () => {
    const engine = engineBuilt ? new PlyEngine(nodeWorker()) : (null as unknown as PlyEngine);
    afterAll(() => engine?.quit());

    it("bench positions", { timeout: 60000 }, async () => {
        await engine.init();
        const fens = benchFens();
        expect(fens.length).toBe(50);
        const tally: Tally = { positions: 0, mismatches: [], bishopsCase: 0 };
        for (const [i, fen] of fens.entries()) {
            engine.position(fen);
            compare(new Chess(fen), await engine.legalMoves(), `bench ${i + 1}`, tally);
        }
        expect(tally.mismatches).toEqual([]);
    });

    // CI only: on the laptop at Idle priority (the low-CPU rule) it took 36
    // minutes against its 5-minute limit. PLY_CROSSCHECK=1 runs it locally.
    it.runIf(!!process.env.CI || !!process.env.PLY_CROSSCHECK)(`${GAMES} seeded random games`, { timeout: 300000 }, async () => {
        const tally: Tally = { positions: 0, mismatches: [], bishopsCase: 0 };
        const endings: Record<string, number> = {};
        const sanMismatches: string[] = [];
        const fromSanMismatches: string[] = [];
        let sanMoves = 0;
        const random = rng(20261206);
        for (let g = 0; g < GAMES; g++) {
            const c = new Chess();
            const moves: string[] = [];
            // Every 4th game shuffles knights now and then, so repetitions happen.
            const shuffler = g % 4 === 3;
            for (let ply = 0; ply <= MAX_PLIES; ply++) {
                engine.position("startpos", moves);
                const lm = await engine.legalMoves();
                compare(c, lm, `game ${g + 1} ply ${ply}`, tally);
                if (lm.status !== "ongoing" || tally.mismatches.length > 20) {
                    endings[lm.status] = (endings[lm.status] ?? 0) + 1;
                    break;
                }
                const legal = c.moves({ verbose: true });
                const knights = legal.filter((m) => m.piece === "n" && !m.captured);
                const pool = shuffler && knights.length && random() < 0.7 ? knights : legal;
                const m = pool[Math.floor(random() * pool.length)]!;
                c.move(m);
                moves.push(uciOf(m));
            }
            // SAN for the whole game, from the engine ("san") against chess.js.
            engine.position("startpos");
            const san = await engine.san(moves, 20000);
            const want = c.history();
            sanMoves += want.length;
            want.forEach((w, i) => {
                if (san[i] !== w) sanMismatches.push(`game ${g + 1} move ${i + 1} (${moves[i]}): engine ${san[i]}, chess.js ${w}`);
            });
            // And back: chess.js's SAN through the engine's "fromsan" gives the moves played.
            engine.position("startpos");
            const back = await engine.fromSan(want, 20000);
            if (back.error || back.uci.join(" ") !== moves.join(" ")) {
                fromSanMismatches.push(`game ${g + 1}: ${back.error ? `${back.error.kind} ${back.error.san} at ${back.error.index + 1}` : "different moves"}`);
            }
        }
        console.log(
            `cross-check: ${tally.positions} positions from ${GAMES} games; endings ${JSON.stringify(endings)}; ` +
                `documented same-coloured-bishops difference: ${tally.bishopsCase}; ` +
                `SAN: ${sanMoves} moves compared, ${sanMismatches.length} differences; ` +
                `fromsan: ${GAMES} games read back, ${fromSanMismatches.length} differences`,
        );
        expect(fromSanMismatches).toEqual([]);
        expect(sanMismatches.slice(0, 20)).toEqual([]);
        expect(tally.mismatches).toEqual([]);
        expect(tally.positions).toBeGreaterThan(2000);
    });
});
