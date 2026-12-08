// @vitest-environment jsdom
import { cleanup, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, describe, expect, it, vi } from "vitest";
import MoveList from "./MoveList";

afterEach(cleanup);

const MOVES = ["e4", "e5", "Nf3", "Nc6", "Bb5", "a6", "Ba4", "Nf6", "O-O", "Be7", "Re1", "b5", "Bb3", "d6", "c3", "O-O"];

describe("MoveList", () => {
    // On a phone the list showed its last rows and "14 earlier moves", which
    // didn't look tappable and couldn't be scrolled (the user, 2026-12-08).
    it("with maxRows, every move is in the list and the list scrolls (no fold)", async () => {
        const onSelect = vi.fn();
        render(<MoveList moves={MOVES} current={MOVES.length - 1} maxRows={2} onSelect={onSelect} />);
        const list = screen.getByTestId("move-list");
        expect(screen.queryByRole("button", { name: /earlier move/ })).toBeNull();
        expect(screen.getAllByRole("button", { name: /^Move \d+ for / })).toHaveLength(MOVES.length);
        expect(list.className).toContain("scroll");
        expect(list.style.getPropertyValue("--rows")).toBe("2");
        await userEvent.click(screen.getByRole("button", { name: "Move 1 for White: e4" }));
        expect(onSelect).toHaveBeenCalledWith(0);
    });

    it("without maxRows, no scroll box of its own", () => {
        render(<MoveList moves={MOVES} current={0} onSelect={() => {}} />);
        expect(screen.getByTestId("move-list").className).not.toContain("scroll");
    });
});
