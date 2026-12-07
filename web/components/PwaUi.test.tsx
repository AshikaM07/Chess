// @vitest-environment jsdom
// Settings' and About's install row (DESIGN.md Weeks 12-13): what it offers
// in each browser state.
import { cleanup, render, screen } from "@testing-library/react";
import userEvent from "@testing-library/user-event";
import { afterEach, describe, expect, it, vi } from "vitest";
import type { PwaState } from "@/lib/pwa";

const state: PwaState = { online: true, caching: false, offlineReady: true, updateReady: false, canPrompt: false, installed: false, ios: false };
const promptInstall = vi.fn(async () => true);
vi.mock("./Pwa", () => ({ usePwa: () => state }));
vi.mock("@/lib/pwa", () => ({ promptInstall: () => promptInstall(), applyUpdate: () => {} }));
import { InstallRow } from "./PwaUi";

const as = (s: Partial<PwaState>) => Object.assign(state, { canPrompt: false, installed: false, ios: false }, s);
afterEach(cleanup);

describe("InstallRow", () => {
    it("with the browser's prompt: Install opens it", async () => {
        as({ canPrompt: true });
        render(<InstallRow />);
        expect(screen.getByText("Install Ply as an app")).toBeTruthy();
        await userEvent.click(screen.getByRole("button", { name: "Install" }));
        expect(promptInstall).toHaveBeenCalledOnce();
    });

    it("on iPhone: the Share menu steps", async () => {
        as({ ios: true });
        render(<InstallRow />);
        await userEvent.click(screen.getByRole("button", { name: "Show how" }));
        expect(screen.getByRole("dialog", { name: "Install Ply on this iPhone" }).textContent).toContain("Add to Home Screen");
    });

    it("no prompt (yet, or in this browser): where to look, and no dead button", () => {
        as({});
        render(<InstallRow />);
        expect(screen.getByText(/In your browser's menu, choose Install app or Add to Home screen/)).toBeTruthy();
        expect(screen.queryByRole("button")).toBeNull();
    });

    it("installed: says so, nothing to press", () => {
        as({ installed: true, canPrompt: true });
        render(<InstallRow />);
        expect(screen.getByText("Installed on this device")).toBeTruthy();
        expect(screen.queryByRole("button")).toBeNull();
    });
});
