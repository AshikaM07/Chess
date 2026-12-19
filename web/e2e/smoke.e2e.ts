// Smoke tests: every page opens in a real browser at a phone size and a
// desktop size (playwright.config.ts) with no console or page errors, and
// shows what it is for. Play and Analysis also need the real engine to
// start (WASM in a Web Worker, cross-origin isolated).
import { expect, test as base, type Page } from "@playwright/test";
import { openPage } from "./helpers/ready";

/** Every test fails if the page logs a console error or throws. */
const test = base.extend<{ errors: string[] }>({
    errors: [
        async ({ page }, use) => {
            const errors: string[] = [];
            page.on("console", (m) => {
                if (m.type() === "error") errors.push(`console: ${m.text()} (${m.location().url})`);
            });
            page.on("pageerror", (e) => errors.push(`page: ${e.message}`));
            page.on("response", (r) => {
                if (r.status() >= 400) errors.push(`http ${r.status()}: ${r.url()}`);
            });
            await use(errors);
            expect(errors, "console or page errors").toEqual([]);
        },
        { auto: true },
    ],
});

const PGN = `[Event "Smoke test"]
[White "You"]
[Black "Ply (Medium)"]
[Result "*"]

1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 *
`;

const wide = (page: Page) => (page.viewportSize()?.width ?? 0) >= 1024;

test("Home", async ({ page }) => {
    await openPage(page, "/");
    if (wide(page)) await expect(page.getByRole("heading", { level: 1, name: "Play Ply." })).toBeVisible();
    await expect(page.getByRole("heading", { name: "New game" })).toBeVisible();
    await expect(page.getByRole("button", { name: "Start game" })).toBeEnabled();
    if (wide(page)) await expect(page.getByRole("navigation", { name: "Main" })).toBeVisible();
});

test("Play: the engine starts and it's your move", async ({ page }) => {
    await openPage(page, "/play/");
    await expect(page.getByRole("heading", { level: 1, name: "You vs Ply" })).toBeVisible();
    await expect(page.getByRole("status").filter({ hasText: "Your move." })).toBeVisible({ timeout: 30_000 });
    await expect(page.getByRole("group", { name: /Chess board/ })).toBeVisible();
});

// The forced failure of lib/support's check: a browser without WebAssembly
// SIMD gets the too-old screen on Play and Analysis, and no engine starts.
for (const path of ["/play/", "/analysis/"]) {
    test(`${path}: a browser without WebAssembly SIMD is told it's too old`, async ({ page }) => {
        await page.addInitScript(() => {
            WebAssembly.validate = () => false;
        });
        const workers: string[] = [];
        page.on("worker", (w) => workers.push(w.url()));
        await page.goto(path);
        // Filtered: Next's route announcer is also a role="alert".
        const screen = page.getByRole("alert").filter({ hasText: "This browser is too old for Ply" });
        await expect(screen).toBeVisible();
        await expect(screen).toContainText("ENGINE_UNSUPPORTED");
        expect(workers).toEqual([]);
    });
}

test("Import PGN: the text is checked as you type", async ({ page }) => {
    await openPage(page, "/analysis/");
    await expect(page.getByRole("heading", { level: 1, name: "Analyse a game" })).toBeVisible();
    const text = page.getByLabel("PGN text");
    await text.fill("1. e4 e5 2. Ke5 *");
    await expect(page.getByRole("status").filter({ hasText: /Line 1, column \d+/ })).toBeVisible({ timeout: 30_000 });
    await text.fill(PGN);
    await expect(page.getByRole("status").filter({ hasText: /Valid PGN/ })).toBeVisible();
});

test("Analysis: Ply analyses an imported game", async ({ page }) => {
    await openPage(page, "/analysis/");
    await page.getByLabel("PGN text").fill(PGN);
    await page.getByRole("button", { name: "Analyse game" }).click({ timeout: 30_000 });
    const bar = page.getByRole("meter", { name: "Evaluation, White's point of view" }).first();
    await expect(bar).not.toHaveAttribute("aria-valuetext", "no evaluation yet", { timeout: 30_000 });
});

test("Saved games: empty on a new device", async ({ page }) => {
    await openPage(page, "/saved/");
    await expect(page.getByRole("heading", { level: 1, name: "Saved games" })).toBeVisible();
    await expect(page.getByRole("heading", { name: "No saved games yet" })).toBeVisible();
});

test("Settings: light theme applies at once", async ({ page }) => {
    await openPage(page, "/settings/");
    await expect(page.getByRole("heading", { level: 1, name: "Settings" })).toBeVisible();
    await page.getByRole("radiogroup", { name: "Theme" }).getByRole("radio", { name: "Light" }).click();
    await expect(page.locator("html")).toHaveAttribute("data-theme", "light");
});

test("About: the notice and credits", async ({ page }) => {
    await openPage(page, "/about/");
    await expect(page.getByRole("heading", { level: 1, name: "About" })).toBeVisible();
    await expect(page.getByText(/All rights reserved/).first()).toBeVisible();
});
