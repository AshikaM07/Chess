// Engine ready on Play under a 4x CPU slowdown (DESIGN.md, Weeks 10-11;
// budgets.json engineReadyMs): from opening the page to "Your move.", which
// needs the page, the engine's download and start, and the first legal
// moves. Chromium's DevTools throttling; a phone-sized, touch viewport.
import { readFileSync } from "node:fs";
import { expect, test } from "@playwright/test";

const budget: number = JSON.parse(readFileSync(new URL("../budgets.json", import.meta.url), "utf8")).engineReadyMs;

test.skip(({ isMobile }) => !isMobile, "measured once, on the phone project");

test(`Play: engine ready within ${budget} ms at a 4x CPU slowdown`, async ({ browser, viewport }) => {
    // Each run in a fresh context: nothing cached from the run before. Judged
    // on the median of 5, like Lighthouse's runs: on CI's shared machines one
    // run swings from 0.9 to 2.3 s (LOG.md, Weeks 12-13).
    const RUNS = 5;
    const times: number[] = [];
    let line = "";
    for (let i = 0; i < RUNS; i++) {
        const context = await browser.newContext({ baseURL: test.info().project.use.baseURL, viewport, isMobile: true, hasTouch: true });
        const page = await context.newPage();
        const cdp = await context.newCDPSession(page);
        await cdp.send("Emulation.setCPUThrottlingRate", { rate: 4 });
        const t0 = Date.now();
        await page.goto("/play/");
        await expect(page.getByRole("status").filter({ hasText: "Your move." })).toBeVisible({ timeout: 30_000 });
        times.push(Date.now() - t0);
        line = (await page.getByTestId("timing").textContent()) ?? "";
        await context.close();
    }
    const median = [...times].sort((a, b) => a - b)[Math.floor(RUNS / 2)]!;
    console.log(`engine ready at 4x CPU slowdown, fresh contexts: ${times.join(", ")} ms (median ${median}); the page's own line, last run: ${line}`);
    expect(median).toBeLessThanOrEqual(budget);
});
