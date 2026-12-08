// @vitest-environment jsdom
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { useState } from "react";
import { afterEach, describe, expect, it } from "vitest";
import MovesSheet, { AllMovesButton } from "./MovesSheet";

afterEach(cleanup);

function Harness() {
    const [open, setOpen] = useState(false);
    const [picked, setPicked] = useState("none");
    return (
        <>
            <AllMovesButton onOpen={() => setOpen(true)} />
            <span data-testid="picked">{picked}</span>
            <MovesSheet open={open} onClose={() => setOpen(false)} current={0}>
                <button type="button" aria-current="step" onClick={() => setPicked("e4")}>
                    e4
                </button>
            </MovesSheet>
        </>
    );
}

describe("MovesSheet", () => {
    it("opens from All moves; a move inside works and the sheet stays open; ✕ closes and focus goes back", async () => {
        render(<Harness />);
        expect(screen.queryByRole("dialog")).toBeNull();
        const opener = screen.getByRole("button", { name: "All moves" });
        await userEvent.click(opener);
        const dialog = screen.getByRole("dialog", { name: "All moves" });
        expect(dialog.getAttribute("aria-modal")).toBe("true");
        expect(document.activeElement).toBe(screen.getByRole("button", { name: "Close moves" }));
        await userEvent.click(screen.getByRole("button", { name: "e4" }));
        expect(screen.getByTestId("picked").textContent).toBe("e4");
        expect(screen.getByRole("dialog")).toBeTruthy();
        await userEvent.click(screen.getByRole("button", { name: "Close moves" }));
        expect(screen.queryByRole("dialog")).toBeNull();
        expect(document.activeElement).toBe(opener);
    });

    it("a tap above the sheet and Escape close it", async () => {
        render(<Harness />);
        await userEvent.click(screen.getByRole("button", { name: "All moves" }));
        await userEvent.click(screen.getByTestId("moves-backdrop"));
        expect(screen.queryByRole("dialog")).toBeNull();
        await userEvent.click(screen.getByRole("button", { name: "All moves" }));
        await userEvent.keyboard("{Escape}");
        expect(screen.queryByRole("dialog")).toBeNull();
    });

    it("a swipe down on the handle closes it; a short one doesn't", async () => {
        render(<Harness />);
        await userEvent.click(screen.getByRole("button", { name: "All moves" }));
        const handle = screen.getByRole("dialog").firstElementChild as HTMLElement;
        fireEvent.pointerDown(handle, { pointerId: 1, clientY: 400 });
        fireEvent.pointerMove(handle, { pointerId: 1, clientY: 420 });
        fireEvent.pointerUp(handle, { pointerId: 1, clientY: 420 });
        expect(screen.getByRole("dialog")).toBeTruthy();
        fireEvent.pointerDown(handle, { pointerId: 2, clientY: 400 });
        fireEvent.pointerMove(handle, { pointerId: 2, clientY: 500 });
        fireEvent.pointerUp(handle, { pointerId: 2, clientY: 500 });
        expect(screen.queryByRole("dialog")).toBeNull();
    });
});
