import { describe, expect, it } from "vitest";
import { START_FEN } from "./game";
import { isLight, kingSquare, movableSquares, placement, screenOf, squareAt, targetsFrom } from "./board";

describe("board helpers", () => {
    it("reads the placement of a FEN", () => {
        const p = placement(START_FEN);
        expect(p.size).toBe(32);
        expect(p.get("e1")).toBe("K");
        expect(p.get("d8")).toBe("q");
        expect(p.get("a2")).toBe("P");
        expect(p.get("e4")).toBeUndefined();
        const q = placement("4k3/P7/8/8/8/8/8/4K3 w - - 0 1");
        expect([...q.entries()].sort()).toEqual([["a7", "P"], ["e1", "K"], ["e8", "k"]]);
    });

    it("maps squares to the screen for both orientations, and back", () => {
        expect(squareAt(0, 0, "white")).toBe("a8");
        expect(squareAt(7, 7, "white")).toBe("h1");
        expect(squareAt(0, 0, "black")).toBe("h1");
        expect(squareAt(7, 7, "black")).toBe("a8");
        for (const o of ["white", "black"] as const) {
            for (let r = 0; r < 8; r++) for (let c = 0; c < 8; c++) expect(screenOf(squareAt(r, c, o), o)).toEqual({ row: r, col: c });
        }
    });

    it("square colours", () => {
        expect(isLight("a1")).toBe(false);
        expect(isLight("h1")).toBe(true);
        expect(isLight("e4")).toBe(true);
    });

    it("finds the king, the movable squares and the targets", () => {
        expect(kingSquare(placement(START_FEN), "black")).toBe("e8");
        expect(kingSquare(placement("8/8/8/8/8/8/8/8 w - - 0 1"), "white")).toBeNull();
        const moves = ["e2e4", "e2e3", "a7a8q", "a7a8r", "a7a8b", "a7a8n", "a7b8q"];
        expect([...movableSquares(moves)].sort()).toEqual(["a7", "e2"]);
        expect(targetsFrom(moves, "a7")).toEqual(
            new Map([
                ["a8", ["a7a8q", "a7a8r", "a7a8b", "a7a8n"]],
                ["b8", ["a7b8q"]],
            ]),
        );
    });
});
