// The legal-moves timing check (/play/?timing) in a browser, at CPU
// slowdowns of 1x, 4x and 6x (DESIGN.md, Weeks 10-11). A measurement, not
// a gate: it prints the numbers and fails only if the check can't finish.
// Opt-in, as it takes minutes:
//
//     PLY_TIMING=1 npx playwright test timing --project=phone
//     PLY_TIMING=1 PLY_TIMING_RATES=4 npx playwright test timing --project=phone
import { expect, test } from "@playwright/test";

const RATES = (process.env.PLY_TIMING_RATES ?? "1,4,6").split(",").map(Number);

test.skip(!process.env.PLY_TIMING, "opt-in: set PLY_TIMING=1");
test.skip(({ isMobile }) => !isMobile, "on the phone project");
test.describe.configure({ timeout: 40 * 60_000 });

for (const rate of RATES) {
    test(`legal-moves timing at a ${rate}x CPU slowdown`, async ({ page }) => {
        const cdp = await page.context().newCDPSession(page);
        await cdp.send("Emulation.setCPUThrottlingRate", { rate });
        await page.goto("/play/?timing");
        const check = page.getByTestId("timing-check");
        await expect(check.getByRole("button", { name: "Start" })).toBeVisible({ timeout: 60_000 });
        await check.getByRole("button", { name: "Start" }).click();
        await expect(check.getByRole("status")).toHaveText(/Done\.|Stopped/, { timeout: 35 * 60_000 });
        const results = await check.getByTestId("timing-results").textContent();
        console.log(`\n[${rate}x CPU slowdown]\n${results}`);
        await expect(check.getByRole("status")).toHaveText("Done.");
    });
}
