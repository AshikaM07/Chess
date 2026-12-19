// @vitest-environment jsdom
import { cleanup, render, screen } from "@testing-library/react";
import { afterEach, describe, expect, it } from "vitest";
import About from "./page";
import { readyOf, serverHtml } from "@/test/ready";

afterEach(cleanup);

describe("About", () => {
    // The user's rule (2026-12-08): data-ready on every page; About has only
    // links, which work before React runs it.
    it("not ready in the server's HTML; ready once React runs it", () => {
        expect(readyOf(serverHtml(<About />))).toBe("false");
        render(<About />);
        expect(readyOf()).toBe("true");
    });

    it("credits the pieces, fonts and frameworks, and shows Ply's copyright notice", () => {
        render(<About />);
        expect(screen.getByRole("heading", { level: 1 }).textContent).toBe("About");
        const credits = screen.getByRole("heading", { name: /Credits/ }).parentElement!.textContent!;
        expect(credits).toContain("Original, made for Ply");
        expect(credits).toContain("Evaluation networkply-75ffcda4");
        expect(credits).toContain("InterSIL Open Font License 1.1");
        expect(credits).toContain("JetBrains MonoSIL Open Font License 1.1");
        expect(credits).toContain("Ply engine and app licenceAll rights reserved");
        expect(credits).toContain("Copyright (c) 2026 Ashika Maji. All rights reserved.");
        expect(credits).toContain("The name “Ply” and the Ply logo are not licensed for reuse.");
        expect(credits).toContain("React, Next.jsMIT License");
        expect(screen.getByRole("link", { name: /Back to the game/ }).getAttribute("href")).toBe("/");
        expect(screen.getByRole("link", { name: /Source on GitHub/ }).getAttribute("href")).toBe("https://github.com/AshikaM07/Chess");
    });
});
