import { describe, expect, it } from "vitest";
import { parseInfo } from "./ply-engine";
import { addInfo, countText, createThrottle, emptySearch, numberLine, scoreNote, scoreText, speedText, whiteShare } from "./thinking";

const fold = (mover: "white" | "black", lines: string[]) =>
    lines.reduce((v, l) => addInfo(v, parseInfo(l)!), emptySearch(mover));

describe("search view", () => {
    it("folds info lines: depth, score, nodes, speed, PV and the depth graph", () => {
        const v = fold("white", [
            "info depth 1 seldepth 1 score cp 20 nodes 21 nps 21000 time 1 pv e2e4",
            "info depth 2 seldepth 3 score cp 10 nodes 120 nps 60000 time 2 pv e2e4 e7e5",
            "info depth 3 seldepth 5 score cp 34 lowerbound nodes 600 time 4",
            "info depth 3 seldepth 6 score cp 30 nodes 900 nps 150000 time 6 pv d2d4 d7d5 c2c4",
            "info string tt probes 5",
        ]);
        expect(v).toMatchObject({ depth: 3, seldepth: 6, nodes: 900, nps: 150000, timeMs: 6, pv: ["d2d4", "d7d5", "c2c4"], bound: null });
        expect(v.score).toEqual({ kind: "cp", value: 30 });
        expect(v.graph).toEqual([
            { timeMs: 1, depth: 1 },
            { timeMs: 2, depth: 2 },
            { timeMs: 4, depth: 3 },
        ]);
    });

    it("turns the mover's score into White's", () => {
        expect(fold("black", ["info depth 4 score cp 50 pv e7e5"]).score).toEqual({ kind: "cp", value: -50 });
        expect(fold("black", ["info depth 9 score mate 2 pv d8h4"]).score).toEqual({ kind: "mate", value: -2 });
        expect(fold("white", ["info depth 9 score mate -3 pv a1a2"]).score).toEqual({ kind: "mate", value: -3 });
    });

    it("works out nps from nodes and time when the line has none", () => {
        expect(fold("white", ["info depth 5 nodes 5000 time 10"]).nps).toBe(500000);
    });
});

describe("formatting", () => {
    it("scores and notes", () => {
        expect(scoreText({ kind: "cp", value: 48 })).toBe("+0.48");
        expect(scoreText({ kind: "cp", value: -120 })).toBe("-1.20");
        expect(scoreText({ kind: "cp", value: 0 })).toBe("0.00");
        expect(scoreText({ kind: "mate", value: 3 })).toBe("#3");
        expect(scoreText({ kind: "mate", value: -2 })).toBe("#-2");
        expect(scoreText(null)).toBe("…");
        expect(scoreNote({ kind: "cp", value: 10 })).toBe("The position is equal");
        expect(scoreNote({ kind: "cp", value: 62 })).toBe("White is slightly better");
        expect(scoreNote({ kind: "cp", value: -150 })).toBe("Black is better");
        expect(scoreNote({ kind: "cp", value: 900 })).toBe("White is winning");
        expect(scoreNote({ kind: "mate", value: -4 })).toBe("Black mates in 4");
    });

    it("the eval bar's share: logistic, capped at 3-97%, mate fills it", () => {
        expect(whiteShare(null)).toBe(0.5);
        expect(whiteShare({ kind: "cp", value: 0 })).toBe(0.5);
        expect(whiteShare({ kind: "cp", value: 62 })).toBeCloseTo(1 / (1 + Math.exp(-0.55 * 0.62)), 6);
        expect(whiteShare({ kind: "cp", value: 5000 })).toBe(0.97);
        expect(whiteShare({ kind: "cp", value: -5000 })).toBe(0.03);
        expect(whiteShare({ kind: "mate", value: 1 })).toBe(1);
        expect(whiteShare({ kind: "mate", value: -1 })).toBe(0);
    });

    it("speeds and counts", () => {
        expect(speedText(1420000)).toBe("1.42 Mn/s");
        expect(speedText(118000)).toBe("118 kn/s");
        expect(speedText(0)).toBe("—");
        expect(countText(9_800_000)).toBe("9.8M");
        expect(countText(312_400)).toBe("312k");
        expect(countText(950)).toBe("950");
    });

    it("numbers a SAN line from either side", () => {
        expect(numberLine(["Nd5", "Bxd5", "exd5"], 13, "white")).toEqual(["13.", "Nd5", "Bxd5", "14.", "exd5"]);
        expect(numberLine(["Bxd5", "exd5", "Ne7"], 13, "black")).toEqual(["13…", "Bxd5", "14.", "exd5", "Ne7"]);
        expect(numberLine([], 1, "white")).toEqual([]);
    });
});

describe("render throttle", () => {
    it("renders at most once per frame and at most 10 times a second", () => {
        let t = 0;
        const frames: (() => void)[] = [];
        let renders = 0;
        const th = createThrottle(() => renders++, 100, (cb) => frames.push(cb), () => t);
        // 2 seconds of 60 fps frames, with info lines arriving 5 times per frame.
        for (let f = 0; f < 120; f++) {
            for (let k = 0; k < 5; k++) th.poke();
            t += 1000 / 60;
            const due = frames.splice(0);
            due.forEach((cb) => cb());
        }
        expect(renders).toBeGreaterThanOrEqual(18);
        expect(renders).toBeLessThanOrEqual(20);
    });

    it("renders once after a burst, and not after stop", () => {
        let t = 0;
        const frames: (() => void)[] = [];
        let renders = 0;
        const th = createThrottle(() => renders++, 100, (cb) => frames.push(cb), () => t);
        th.poke();
        th.poke();
        frames.splice(0).forEach((cb) => cb());
        expect(renders).toBe(1);
        th.poke();
        th.stop();
        t += 500;
        frames.splice(0).forEach((cb) => cb());
        expect(renders).toBe(1);
    });
});
