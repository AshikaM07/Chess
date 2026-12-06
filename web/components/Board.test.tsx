// @vitest-environment jsdom
import { cleanup, render } from "@testing-library/react";
import { afterEach, describe, expect, it } from "vitest";
import { START_FEN } from "@/lib/game";
import Board, { type BoardProps } from "./Board";

const props = (over: Partial<BoardProps> = {}): BoardProps => ({
    fen: START_FEN,
    legalMoves: [],
    orientation: "white",
    interactive: false,
    onMove: () => {},
    ...over,
});

const squares = (c: HTMLElement) => [...c.querySelectorAll<HTMLElement>("[data-square]")].map((e) => e.dataset.square);
const sq = (c: HTMLElement, s: string) => c.querySelector<HTMLElement>(`[data-square="${s}"]`)!;

afterEach(cleanup);

describe("Board (static)", () => {
    it("draws 64 squares, a8 top-left for white and h1 top-left for black", () => {
        const { container, rerender } = render(<Board {...props()} />);
        const white = squares(container);
        expect(white).toHaveLength(64);
        expect(white[0]).toBe("a8");
        expect(white[63]).toBe("h1");
        rerender(<Board {...props({ orientation: "black" })} />);
        const black = squares(container);
        expect(black[0]).toBe("h1");
        expect(black[63]).toBe("a8");
    });

    it("places the pieces from the FEN", () => {
        const { container } = render(<Board {...props({ fen: "4k3/P7/8/8/8/8/8/4K3 w - - 0 1" })} />);
        expect(sq(container, "e1").querySelector(".piece.white")?.textContent).toBe("K");
        expect(sq(container, "e8").querySelector(".piece.black")?.textContent).toBe("K");
        expect(sq(container, "a7").querySelector(".piece.white")).not.toBeNull();
        expect(container.querySelectorAll(".piece")).toHaveLength(3);
    });

    it("highlights the last move and the king in check", () => {
        const fen = "rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3";
        const { container } = render(<Board {...props({ fen, lastMove: "d8h4", check: true })} />);
        expect(sq(container, "d8").classList).toContain("lastMove");
        expect(sq(container, "h4").classList).toContain("lastMove");
        expect(sq(container, "e1").classList).toContain("inCheck");
        expect(sq(container, "e8").classList).not.toContain("inCheck");
    });

    it("labels files on the bottom row and ranks on the left column, flipped for black", () => {
        const label = (c: HTMLElement, s: string, k: "file" | "rank") => sq(c, s).querySelector(`.${k}`)?.textContent;
        const { container, rerender } = render(<Board {...props()} />);
        expect([label(container, "a1", "file"), label(container, "a1", "rank")]).toEqual(["a", "1"]);
        expect([label(container, "h1", "file"), label(container, "h1", "rank")]).toEqual(["h", undefined]);
        expect([label(container, "a8", "file"), label(container, "a8", "rank")]).toEqual([undefined, "8"]);
        rerender(<Board {...props({ orientation: "black" })} />);
        expect([label(container, "h8", "file"), label(container, "h8", "rank")]).toEqual(["h", "8"]);
        expect(label(container, "a8", "file")).toBe("a");
    });
});
