// @vitest-environment jsdom
import { cleanup, render } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, describe, expect, it, vi } from "vitest";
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

const START_MOVES = ["a2a3", "a2a4", "b2b3", "b2b4", "e2e3", "e2e4", "g1f3", "g1h3", "b1a3", "b1c3"];

describe("Board (tap-to-move)", () => {
    it("tap a piece, then a target: reports the move", async () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        await userEvent.click(sq(container, "e2"));
        expect(sq(container, "e2").classList).toContain("selected");
        expect(sq(container, "e3").classList).toContain("target");
        expect(sq(container, "e4").classList).toContain("target");
        expect(sq(container, "d4").classList).not.toContain("target");
        await userEvent.click(sq(container, "e4"));
        expect(onMove).toHaveBeenCalledWith("e2e4");
        expect(sq(container, "e2").classList).not.toContain("selected");
    });

    it("an illegal target clears the selection and reports nothing", async () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        await userEvent.click(sq(container, "e2"));
        await userEvent.click(sq(container, "e5"));
        expect(onMove).not.toHaveBeenCalled();
        expect(container.querySelector(".selected")).toBeNull();
        expect(container.querySelector(".target")).toBeNull();
    });

    it("tapping another movable piece switches; tapping the same piece again deselects", async () => {
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        await userEvent.click(sq(container, "e2"));
        await userEvent.click(sq(container, "g1"));
        expect(sq(container, "g1").classList).toContain("selected");
        expect(sq(container, "f3").classList).toContain("target");
        expect(sq(container, "e4").classList).not.toContain("target");
        await userEvent.click(sq(container, "g1"));
        expect(container.querySelector(".selected")).toBeNull();
    });

    it("pieces without legal moves (and the opponent's) can't be selected", async () => {
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        await userEvent.click(sq(container, "d1"));
        await userEvent.click(sq(container, "e7"));
        expect(container.querySelector(".selected")).toBeNull();
        expect(sq(container, "e2").classList).toContain("movable");
        expect(sq(container, "d1").classList).not.toContain("movable");
    });

    it("does nothing while not interactive", async () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: false, onMove })} />);
        await userEvent.click(sq(container, "e2"));
        await userEvent.click(sq(container, "e4"));
        expect(onMove).not.toHaveBeenCalled();
        expect(container.querySelector(".selected, .movable, .target")).toBeNull();
    });

    it("marks captures with a ring", async () => {
        const fen = "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2";
        const { container } = render(<Board {...props({ fen, legalMoves: ["e4e5", "e4d5"], interactive: true })} />);
        await userEvent.click(sq(container, "e4"));
        expect(sq(container, "d5").classList).toContain("capture");
        expect(sq(container, "e5").classList).not.toContain("capture");
    });

    it("a new position clears the selection", async () => {
        const { container, rerender } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        await userEvent.click(sq(container, "e2"));
        rerender(
            <Board {...props({ fen: "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1", legalMoves: ["e7e5"], interactive: true })} />,
        );
        expect(container.querySelector(".selected")).toBeNull();
    });
});
