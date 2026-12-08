// Full games in a real browser against the real engine (DESIGN.md, Weeks
// 10-11): one as White by tapping squares, one as Black by dragging, each
// played to the end through the UI, with promotions through the picker.
// The game itself: helpers/full-game.ts (Ply on Easy against a second Ply
// in Node at depth 8, so the test side should win).
import { expect, test } from "@playwright/test";
import { openPage } from "./helpers/ready";
import { playFullGame } from "./helpers/full-game";

test.describe.configure({ timeout: 600_000 });
// Across both games the test side must promote at least once, through the
// picker. (Today it is the Black game's c2c1=Q; the games are the same on
// every run, but a change to the engine can change them.)
let gamesPlayed = 0;
let promotionsMade = 0;
test.afterAll(() => {
    if (gamesPlayed === 2) expect(promotionsMade, "promotions by the test side across both games").toBeGreaterThan(0);
});

for (const side of ["white", "black"] as const) {
    test(`a full game as ${side === "white" ? "White, tapping" : "Black, dragging"}`, async ({ page }, info) => {
        // One size is enough for whole games in Chromium; the smoke tests cover
        // the phone. WebKit (the iphone project, CI only) plays the White game
        // at its phone size.
        const webkit = info.project.name === "iphone";
        test.skip(!webkit && (page.viewportSize()?.width ?? 0) < 1024, "full games run at the desktop size");
        test.skip(webkit && side === "black", "WebKit: the White game only");
        const { result, moves, promotions } = await playFullGame(page, side, side === "white" ? "tap" : "drag");
        console.log(`as ${side}: ${result} after ${moves.length} plies or more, ${promotions} promotion(s) by the test side: ${moves.join(" ")}`);
        expect(result).toMatch(/^You win by checkmate/);
        // Saved on the device, and listed.
        await openPage(page, "/saved/");
        await expect(page.getByText(/1 game/).first()).toBeVisible();
        gamesPlayed++;
        promotionsMade += promotions;
    });
}
