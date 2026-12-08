// @vitest-environment jsdom
import { act, cleanup, render, screen } from "@testing-library/react";
import { afterEach, describe, expect, it } from "vitest";
import EngineStatus from "./EngineStatus";

afterEach(cleanup);

describe("EngineStatus", () => {
    it("loading: nothing for the first 300 ms, then the canvas's screen with an indeterminate bar", async () => {
        render(<EngineStatus state="loading" />);
        expect(screen.queryByText("Getting Ply ready")).toBeNull();
        await act(async () => void (await new Promise((r) => setTimeout(r, 350))));
        expect(screen.getByText("Getting Ply ready")).toBeTruthy();
        expect(screen.getByRole("progressbar").getAttribute("aria-valuenow")).toBeNull();
    });

    it("error: what failed, Reload, Copy details, and where to report it", () => {
        render(<EngineStatus state="error" detail="WebAssembly.instantiate: timed out" />);
        expect(screen.getByRole("alert").textContent).toContain("Ply’s engine couldn’t start");
        expect(screen.getByRole("alert").textContent).toContain("ENGINE_INIT_FAILED\nWebAssembly.instantiate: timed out");
        expect(screen.getByRole("button", { name: /Reload/ })).toBeTruthy();
        expect(screen.getByRole("button", { name: /Copy details/ })).toBeTruthy();
        expect(screen.getByRole("link", { name: "report it on GitHub" }).getAttribute("href")).toBe("https://github.com/AshikaM07/ply-chess-engine/issues");
    });
});
