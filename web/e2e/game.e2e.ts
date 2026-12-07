// Full games in a real browser against the real engine (DESIGN.md, Weeks
// 10-11): one as White by tapping squares, one as Black by dragging, each
// played to the end through the UI, with promotions through the picker.
//
// The test's moves come from a second Ply in Node at depth 8, against Ply
// on Easy (depth 2) in the page, so the test side should win. Ply's moves
// are read from the page's move list (SAN, turned into UCI by the helper's
// fromsan), so the test only sees what a player sees.
import { expect, test, type Page } from "@playwright/test";
import { PlyEngine } from "../lib/ply-engine";
import { nodeWorker } from "../test/node-worker";

const MAX_PLIES = 240;

test.describe.configure({ timeout: 600_000 });
// One size is enough for whole games; the smoke tests cover the phone.
test.skip(({ viewport }) => (viewport?.width ?? 0) < 1024, "full games run at the desktop size");

const UCI = /^[a-h][1-8][a-h][1-8][qrbn]?$/;

async function center(page: Page, sq: string) {
    const box = (await page.locator(`button[data-square="${sq}"]`).boundingBox())!;
    return { x: box.x + box.width / 2, y: box.y + box.height / 2 };
}

async function makeMove(page: Page, uci: string, how: "tap" | "drag") {
    const from = uci.slice(0, 2);
    const to = uci.slice(2, 4);
    if (how === "tap") {
        await page.locator(`button[data-square="${from}"]`).click();
        await page.locator(`button[data-square="${to}"]`).click();
    } else {
        const a = await center(page, from);
        const b = await center(page, to);
        await page.mouse.move(a.x, a.y);
        await page.mouse.down();
        await page.mouse.move(b.x, b.y, { steps: 8 });
        await page.mouse.up();
    }
    if (uci.length === 5) {
        const name = { q: /queen/i, r: /rook/i, b: /bishop/i, n: /knight/i }[uci[4] as "q" | "r" | "b" | "n"];
        await page.getByRole("dialog", { name: "Promote to" }).getByRole("button", { name }).click();
    }
}

/** The move list's buttons, in order (their labels end with the move as shown: SAN, or UCI until the SAN arrives). */
const moveButtons = (page: Page) => page.getByTestId("move-list").getByRole("button", { name: /^Move \d+ for (White|Black): / });
/** The move list folds older rows away ("3 earlier moves"), as a player would see it: unfold, then count. */
const listed = (page: Page) => ({
    async count() {
        const earlier = page.getByTestId("move-list").getByRole("button", { name: /earlier move/ });
        if (await earlier.isVisible()) await earlier.click();
        return moveButtons(page).count();
    },
    nth: (i: number) => moveButtons(page).nth(i),
});

// Across both games the test side must promote at least once, through the
// picker. (Today it is the Black game's c2c1=Q; the games are the same on
// every run, but a change to the engine can change them.)
let gamesPlayed = 0;
let promotionsMade = 0;
test.afterAll(() => {
    if (gamesPlayed === 2) expect(promotionsMade, "promotions by the test side across both games").toBeGreaterThan(0);
});

for (const side of ["white", "black"] as const) {
    test(`a full game as ${side === "white" ? "White, tapping" : "Black, dragging"}`, async ({ page }) => {
        const how = side === "white" ? "tap" : "drag";
        const helper = new PlyEngine(nodeWorker());
        try {
            await helper.init();
            await page.goto("/");
            await page.getByRole("radiogroup", { name: "Play as" }).getByRole("radio", { name: side === "white" ? "White" : "Black" }).click();
            await page.getByRole("radiogroup", { name: "Engine strength" }).getByRole("radio", { name: "Easy" }).click();
            await page.getByRole("radiogroup", { name: "Clock" }).getByRole("radio", { name: "Off" }).click();
            await page.getByRole("button", { name: "Start game" }).click();
            await expect(page).toHaveURL(/\/play\/$/);

            // The status line, read as text: once the game-over modal opens, the
            // page behind it is inert and out of reach of role queries.
            const statusText = async () => (await page.locator('[role="status"]').first().textContent()) ?? "";
            const yourMove = page.getByRole("status").filter({ hasText: /Your move/ });
            const gameOver = page.getByRole("dialog").filter({ hasText: /You win|Ply wins|Draw/i });
            const moves: string[] = [];
            let promotions = 0;
            while (moves.length < MAX_PLIES) {
                await expect(yourMove.or(gameOver)).toBeVisible({ timeout: 60_000 });
                if (await gameOver.isVisible()) break;
                // Catch up with Ply's moves, as the move list shows them: on your
                // move the list holds an even number of moves as White, odd as Black.
                await expect.poll(async () => (await listed(page).count()) % 2).toBe(side === "white" ? 0 : 1);
                const shown = await listed(page).count();
                while (moves.length < shown) {
                    const label = (await listed(page).nth(moves.length).getAttribute("aria-label"))!;
                    const text = label.slice(label.indexOf(": ") + 2);
                    if (UCI.test(text)) moves.push(text);
                    else {
                        helper.position("startpos", moves);
                        const { uci, error } = await helper.fromSan([text]);
                        expect(error, `Ply's move ${text}`).toBeNull();
                        moves.push(uci[0]!);
                    }
                }

                helper.position("startpos", moves);
                const best = await helper.go("depth 8", { timeoutMs: 60_000 });
                const move = best.move;
                if (move.length === 5) promotions++;
                await makeMove(page, move, how);
                moves.push(move);
                // Our move is listed (Ply on Easy may already have answered), or it ended the game.
                await expect.poll(async () => (await gameOver.isVisible()) || (await listed(page).count()) >= moves.length, { timeout: 10_000 }).toBe(true);
            }

            const result = await statusText();
            console.log(`as ${side}: ${result} after ${moves.length} plies or more, ${promotions} promotion(s) by the test side: ${moves.join(" ")}`);
            expect(result).toMatch(/^You win by checkmate/);
            await expect(gameOver).toBeVisible();
            // Saved on the device, and listed.
            await page.goto("/saved/");
            await expect(page.getByText(/1 game/).first()).toBeVisible();
            gamesPlayed++;
            promotionsMade += promotions;
        } finally {
            helper.quit();
        }
    });
}
