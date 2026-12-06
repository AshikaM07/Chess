// @vitest-environment jsdom
import { render, screen } from "@testing-library/react";
import { describe, expect, it } from "vitest";
import About from "./page";

describe("About", () => {
    it("credits the pieces, fonts and frameworks, and keeps the licence placeholder visible", () => {
        render(<About />);
        expect(screen.getByRole("heading", { level: 1 }).textContent).toBe("About");
        const credits = screen.getByRole("heading", { name: /Credits/ }).parentElement!.textContent!;
        expect(credits).toContain("Original, made for Ply");
        expect(credits).toContain("InterSIL Open Font License 1.1");
        expect(credits).toContain("JetBrains MonoSIL Open Font License 1.1");
        expect(credits).toContain("[LICENCE]");
        expect(screen.getByRole("link", { name: /Back to the game/ }).getAttribute("href")).toBe("/");
        expect(screen.getByRole("link", { name: /Source on GitHub/ }).getAttribute("href")).toBe("https://github.com/AshikaM07/Chess");
    });
});
