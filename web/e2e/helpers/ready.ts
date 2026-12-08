// Every page marks itself ready (main[data-ready="true"]) once React runs it
// and what it loads first is in: saved data, or the engine on Play and
// Analysis (the user's rule, 2026-12-08). Tests wait for that, never retry taps.
import { expect, type Page } from "@playwright/test";

/** Waits until the page says it's ready. */
export async function waitReady(page: Page, timeout = 60_000) {
    await expect(page.locator('main[data-ready="true"]')).toHaveCount(1, { timeout });
}

/** Opens `path` and waits until the page is ready. */
export async function openPage(page: Page, path: string) {
    await page.goto(path);
    await waitReady(page);
}
