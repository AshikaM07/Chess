// @vitest-environment jsdom
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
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
        expect(sq(container, "e1").querySelector("[data-piece]")?.getAttribute("data-piece")).toBe("wK");
        expect(sq(container, "e8").querySelector("[data-piece]")?.getAttribute("data-piece")).toBe("bK");
        expect(sq(container, "a7").querySelector('[data-piece^="w"]')).not.toBeNull();
        expect(container.querySelectorAll("[data-piece]")).toHaveLength(3);
    });

    it("highlights the last move and the king in check", () => {
        const fen = "rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3";
        const { container } = render(<Board {...props({ fen, lastMove: "d8h4", check: true })} />);
        expect(sq(container, "d8").classList).toContain("lastMove");
        expect(sq(container, "h4").classList).toContain("lastMove");
        expect(sq(container, "e1").classList).toContain("inCheck");
        expect(sq(container, "e8").classList).not.toContain("inCheck");
    });

    it("labels files along the bottom and ranks down the left, flipped for black, outside the square buttons", () => {
        const coords = (c: HTMLElement, k: "file" | "rank") => [...c.querySelectorAll(`.coords .${k}`)].map((e) => e.textContent).join("");
        const { container, rerender } = render(<Board {...props()} />);
        expect([coords(container, "file"), coords(container, "rank")]).toEqual(["abcdefgh", "87654321"]);
        expect(container.querySelector(".coords")?.getAttribute("aria-hidden")).toBe("true");
        // A square's text is only its piece: its name already says where it is (axe).
        expect(container.querySelector("button[data-square] .file, button[data-square] .rank")).toBeNull();
        rerender(<Board {...props({ orientation: "black" })} />);
        expect([coords(container, "file"), coords(container, "rank")]).toEqual(["hgfedcba", "12345678"]);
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

    // The legal moves are asked for after every move: a tap before they arrive
    // was lost (the emulator test touched d2 right after Ply's 1...d5).
    it("a tap while waiting for the legal moves selects the piece when they arrive", async () => {
        const { container, rerender } = render(<Board {...props({ waiting: true })} />);
        await userEvent.click(sq(container, "e2"));
        expect(container.querySelector(".selected")).toBeNull();
        rerender(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        expect(sq(container, "e2").classList).toContain("selected");
        expect(sq(container, "e4").classList).toContain("target");
    });

    it("a piece and a target tapped while waiting play the move when the legal moves arrive", async () => {
        const onMove = vi.fn();
        const { container, rerender } = render(<Board {...props({ waiting: true, onMove })} />);
        await userEvent.click(sq(container, "e2"));
        await userEvent.click(sq(container, "e4"));
        expect(onMove).not.toHaveBeenCalled();
        rerender(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        expect(onMove).toHaveBeenCalledWith("e2e4");
    });

    // The case the emulator hit: after Ply's 1...d5 Play shows a preview FEN
    // (the old move counters) until the engine's answer, whose FEN differs
    // only there. Keyed by the whole FEN, the tap on d2 was thrown away.
    it("a tap kept while waiting survives the engine's FEN differing from the preview only in counters and en passant", async () => {
        const preview = "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e3 0 1";
        const engine = "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2";
        const { container, rerender } = render(<Board {...props({ fen: preview, waiting: true })} />);
        await userEvent.click(sq(container, "d2"));
        rerender(<Board {...props({ fen: engine, legalMoves: ["d2d3", "d2d4", "e4d5", "g1f3"], interactive: true })} />);
        expect(sq(container, "d2").classList).toContain("selected");
    });

    // Run 48103169239: the press on d2 came 2 ms before the legal moves, its
    // click 16 ms after. The press was ignored (not ready), and the click too
    // (a click on our own piece was left to the press).
    it("a press while waiting and its click after the legal moves arrive: the piece is selected", () => {
        const { container, rerender } = render(<Board {...props({ waiting: true })} />);
        fireEvent.pointerDown(sq(container, "e2"), { pointerId: 3, button: 0 });
        fireEvent.pointerUp(sq(container, "e2"), { pointerId: 3, button: 0 });
        rerender(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        fireEvent.click(sq(container, "e2"), { detail: 1 });
        expect(sq(container, "e2").classList).toContain("selected");
    });

    it("a click on our own piece that no press claimed selects it", () => {
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        fireEvent.click(sq(container, "g1"), { detail: 1 });
        expect(sq(container, "g1").classList).toContain("selected");
    });

    it("taps while waiting are dropped if they turn out illegal, or the position changes", async () => {
        const onMove = vi.fn();
        const { container, rerender } = render(<Board {...props({ waiting: true, onMove })} />);
        await userEvent.click(sq(container, "e2"));
        await userEvent.click(sq(container, "e5"));
        rerender(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        expect(onMove).not.toHaveBeenCalled();
        expect(container.querySelector(".selected")).toBeNull();
        const after = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1";
        rerender(<Board {...props({ fen: after, waiting: true, onMove })} />);
        await userEvent.click(sq(container, "e7"));
        rerender(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        expect(container.querySelector(".selected")).toBeNull();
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

// The board is 400 px square at (0, 0): each square is 50 px.
function mockBox(container: HTMLElement) {
    const board = container.firstElementChild as HTMLElement;
    board.getBoundingClientRect = () => ({ left: 0, top: 0, width: 400, height: 400, right: 400, bottom: 400, x: 0, y: 0, toJSON: () => ({}) });
    return board;
}
/** The centre of `sq` on the 400 px board, white at the bottom. */
const at = (sq: string) => ({ clientX: ("abcdefgh".indexOf(sq[0]!) + 0.5) * 50, clientY: (8 - Number(sq[1]) + 0.5) * 50 });

function drag(container: HTMLElement, from: string, to: { clientX: number; clientY: number }) {
    const board = mockBox(container);
    fireEvent.pointerDown(sq(container, from), { pointerId: 7, button: 0, ...at(from) });
    fireEvent.pointerMove(board, { pointerId: 7, clientX: (at(from).clientX + to.clientX) / 2, clientY: (at(from).clientY + to.clientY) / 2 });
    fireEvent.pointerMove(board, { pointerId: 7, ...to });
    fireEvent.pointerUp(board, { pointerId: 7, ...to });
}

describe("Board (drag)", () => {
    it("drag a piece to a target: reports the move", () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        drag(container, "g1", at("f3"));
        expect(onMove).toHaveBeenCalledWith("g1f3");
    });

    it("shows the dragged piece under the pointer and fades its square", () => {
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        const board = mockBox(container);
        fireEvent.pointerDown(sq(container, "e2"), { pointerId: 1, button: 0, ...at("e2") });
        expect(screen.queryByTestId("drag-ghost")).toBeNull();  // not yet: could still be a tap
        fireEvent.pointerMove(board, { pointerId: 1, clientX: 230, clientY: 260 });
        const ghost = screen.getByTestId("drag-ghost");
        expect(ghost.style.transform).toBe("translate(205px, 235px)");  // centred: 230 - 25, 260 - 25
        expect(sq(container, "e2").classList).toContain("dragOrigin");
        fireEvent.pointerUp(board, { pointerId: 1, clientX: 230, clientY: 260 });
        expect(screen.queryByTestId("drag-ghost")).toBeNull();
    });

    it("dropping on an illegal square or off the board cancels", () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        drag(container, "e2", at("e5"));
        drag(container, "e2", { clientX: 600, clientY: 100 });
        expect(onMove).not.toHaveBeenCalled();
        expect(container.querySelector(".selected")).toBeNull();
    });

    it("dropping back on its own square keeps it selected (then a tap moves it)", async () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        drag(container, "e2", { clientX: at("e2").clientX + 10, clientY: at("e2").clientY + 10 });
        expect(sq(container, "e2").classList).toContain("selected");
        await userEvent.click(sq(container, "e4"));
        expect(onMove).toHaveBeenCalledWith("e2e4");
    });

    it("a press that barely moves is a tap, not a drag", () => {
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        drag(container, "e2", { clientX: at("e2").clientX + 2, clientY: at("e2").clientY + 1 });
        expect(screen.queryByTestId("drag-ghost")).toBeNull();
        expect(sq(container, "e2").classList).toContain("selected");
    });

    it("drags in the black orientation map to the right squares", () => {
        const onMove = vi.fn();
        const fen = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1";
        const { container } = render(<Board {...props({ fen, orientation: "black", legalMoves: ["e7e5", "g8f6"], interactive: true, onMove })} />);
        // Black at the bottom: e7 is at column 3, row 6; e5 at column 3, row 4.
        const board = mockBox(container);
        fireEvent.pointerDown(sq(container, "e7"), { pointerId: 2, button: 0, clientX: 175, clientY: 325 });
        fireEvent.pointerMove(board, { pointerId: 2, clientX: 175, clientY: 225 });
        fireEvent.pointerUp(board, { pointerId: 2, clientX: 175, clientY: 225 });
        expect(onMove).toHaveBeenCalledWith("e7e5");
    });
});

describe("Board (promotion)", () => {
    const fen = "1n2k3/P7/8/8/8/8/8/4K3 w - - 0 1";
    const moves = ["a7a8q", "a7a8r", "a7a8b", "a7a8n", "a7b8q", "a7b8r", "a7b8b", "a7b8n", "e1d1"];

    it("a promotion opens the picker; the choice is reported", async () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ fen, legalMoves: moves, interactive: true, onMove })} />);
        await userEvent.click(sq(container, "a7"));
        await userEvent.click(sq(container, "a8"));
        expect(onMove).not.toHaveBeenCalled();
        const dialog = screen.getByRole("dialog", { name: "Promote to" });
        expect([...dialog.querySelectorAll("button[aria-label]")].map((b) => b.getAttribute("aria-label"))).toEqual([
            "white queen",
            "white knight",
            "white rook",
            "white bishop",
        ]);
        await userEvent.click(screen.getByRole("button", { name: "white knight" }));
        expect(onMove).toHaveBeenCalledWith("a7a8n");
        expect(screen.queryByRole("dialog")).toBeNull();
    });

    it("a capturing promotion by drag opens the picker too", async () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ fen, legalMoves: moves, interactive: true, onMove })} />);
        drag(container, "a7", at("b8"));
        await userEvent.click(screen.getByRole("button", { name: "white queen" }));
        expect(onMove).toHaveBeenCalledWith("a7b8q");
    });

    it("Cancel, Escape and a tap outside close the picker without a move", async () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ fen, legalMoves: moves, interactive: true, onMove })} />);
        const open = async () => {
            await userEvent.click(sq(container, "a7"));
            await userEvent.click(sq(container, "a8"));
            expect(screen.getByRole("dialog")).toBeTruthy();
        };
        await open();
        await userEvent.click(screen.getByRole("button", { name: "Cancel" }));
        expect(screen.queryByRole("dialog")).toBeNull();
        await open();
        await userEvent.keyboard("{Escape}");
        expect(screen.queryByRole("dialog")).toBeNull();
        await open();
        await userEvent.click(screen.getByRole("dialog").parentElement!);
        expect(screen.queryByRole("dialog")).toBeNull();
        expect(onMove).not.toHaveBeenCalled();
    });

    it("the picker offers only the promotions the engine listed, in black's colours for black", async () => {
        const { container } = render(
            <Board
                {...props({ fen: "4k3/8/8/8/8/8/p7/4K3 b - - 0 1", orientation: "black", legalMoves: ["a2a1q", "a2a1n"], interactive: true })}
            />,
        );
        await userEvent.click(sq(container, "a2"));
        await userEvent.click(sq(container, "a1"));
        const labels = [...screen.getByRole("dialog").querySelectorAll("button[aria-label]")].map((b) => b.getAttribute("aria-label"));
        expect(labels).toEqual(["black queen", "black knight"]);
    });
});

describe("Board (accessibility)", () => {
    it("is one Tab stop; arrows move the focus in screen directions; Enter picks up and drops", async () => {
        const onMove = vi.fn();
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true, onMove })} />);
        const stops = container.querySelectorAll('[data-square][tabindex="0"]');
        expect(stops).toHaveLength(1);
        await userEvent.tab();
        expect(document.activeElement).toBe(stops[0]);
        // Put the focus on e2: from wherever the Tab stop is, go to a known corner first.
        for (let i = 0; i < 8; i++) await userEvent.keyboard("{ArrowDown}{ArrowLeft}");
        expect((document.activeElement as HTMLElement).dataset.square).toBe("a1");
        await userEvent.keyboard("{ArrowRight}{ArrowRight}{ArrowRight}{ArrowRight}{ArrowUp}");
        expect((document.activeElement as HTMLElement).dataset.square).toBe("e2");
        await userEvent.keyboard("{Enter}");
        expect(sq(container, "e2").getAttribute("aria-pressed")).toBe("true");
        await userEvent.keyboard("{ArrowUp}{ArrowUp}");
        expect((document.activeElement as HTMLElement).dataset.square).toBe("e4");
        expect(document.activeElement?.getAttribute("aria-label")).toBe("e4, empty, legal move");
        await userEvent.keyboard(" ");
        expect(onMove).toHaveBeenCalledWith("e2e4");
        expect(container.querySelectorAll('[data-square][tabindex="0"]')).toHaveLength(1);
    });

    it("arrow keys follow the screen when black is at the bottom", async () => {
        const { container } = render(<Board {...props({ orientation: "black", legalMoves: [], interactive: true })} />);
        sq(container, "e7").focus();
        await userEvent.keyboard("{ArrowUp}");
        expect((document.activeElement as HTMLElement).dataset.square).toBe("e6");
        await userEvent.keyboard("{ArrowLeft}");
        expect((document.activeElement as HTMLElement).dataset.square).toBe("f6");
    });

    it("Escape clears the selection", async () => {
        const { container } = render(<Board {...props({ legalMoves: START_MOVES, interactive: true })} />);
        sq(container, "g1").focus();
        await userEvent.keyboard("{Enter}");
        expect(container.querySelector(".selected")).not.toBeNull();
        await userEvent.keyboard("{Escape}");
        expect(container.querySelector(".selected")).toBeNull();
    });

    it("labels squares with piece and state", () => {
        const fen = "rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3";
        const { container } = render(<Board {...props({ fen, lastMove: "d8h4", check: true })} />);
        expect(sq(container, "h4").getAttribute("aria-label")).toBe("h4, black queen, last move");
        expect(sq(container, "e1").getAttribute("aria-label")).toBe("e1, white king, in check");
        expect(sq(container, "e4").getAttribute("aria-label")).toBe("e4, empty");
        expect(screen.getByRole("group").getAttribute("aria-label")).toBe("Chess board, white at the bottom");
    });

    it("announces each move in a polite live region", () => {
        const { rerender } = render(<Board {...props()} />);
        const live = screen.getByTestId("announcer");
        expect(live.getAttribute("aria-live")).toBe("polite");
        expect(live.textContent).toBe("");
        rerender(<Board {...props({ fen: "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1", lastMove: "e2e4" })} />);
        expect(live.textContent).toBe("white pawn e2 to e4");
        rerender(<Board {...props({ fen: "Q3k3/8/8/8/8/8/8/4K3 b - - 0 1", lastMove: "a7a8q", check: true })} />);
        expect(live.textContent).toBe("white queen a7 to a8 promoted, check");
    });
});
