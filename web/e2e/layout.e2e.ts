// Layout checks at real screen sizes (DESIGN.md, Weeks 10-11; the user's
// layout decisions): no page scrolls sideways; Play's board is whole, on
// screen and full size (in landscape it fills the height: a 0 px board
// once hid there); the phone's control bar stays on screen; and every
// control answers a tap anywhere in a 44 px square around its centre, even
// where the canvas draws it smaller.
import { expect, test, type Page } from "@playwright/test";

const SIZES = [
    { name: "small phone", width: 360, height: 640, mobile: true },
    { name: "phone landscape", width: 640, height: 360, mobile: true },
    { name: "large phone", width: 412, height: 915, mobile: true },
    { name: "Galaxy A05s-like", width: 360, height: 800, mobile: true },
    { name: "large phone landscape", width: 915, height: 412, mobile: true },
    { name: "tablet", width: 768, height: 1024, mobile: true },
    { name: "desktop", width: 1280, height: 800, mobile: false },
];
const PAGES = ["/", "/play/", "/analysis/", "/saved/", "/settings/", "/about/"];

/** Controls that miss taps within the 44 px square around their centre. */
function smallTouchAreas(page: Page) {
    return page.evaluate(async () => {
        const misses: string[] = [];
        const controls = [...document.querySelectorAll<HTMLElement>("button, a[href], [role=radio], [role=switch], [role=tab], select, textarea, input:not([type=hidden])")].filter((el) => {
            if (el.closest('[aria-label^="Chess board"]')) return false; // squares: sized by the board
            if (el.closest("p") && el.tagName === "A") return false; // links inside a sentence (WCAG's inline exception)
            const r = el.getBoundingClientRect();
            return r.width > 0 && r.height > 0 && getComputedStyle(el).visibility !== "hidden";
        });
        for (const el of controls) {
            el.scrollIntoView({ block: "center", inline: "center" });
            await new Promise(requestAnimationFrame);
            const r = el.getBoundingClientRect();
            const cx = r.left + r.width / 2;
            const cy = r.top + r.height / 2;
            const dx = Math.max(r.width, 44) / 2 - 1;
            const dy = Math.max(r.height, 44) / 2 - 1;
            for (const [x, y] of [[cx, cy - dy], [cx, cy + dy], [cx - dx, cy], [cx + dx, cy]] as const) {
                if (x < 0 || y < 0 || x >= innerWidth || y >= innerHeight) continue; // at the screen's edge
                const hit = document.elementFromPoint(x, y);
                if (!hit || !(el === hit || el.contains(hit))) {
                    const name = (el.getAttribute("aria-label") || el.textContent || el.tagName).trim().slice(0, 30);
                    misses.push(`${name} (${Math.round(r.width)}×${Math.round(r.height)}) at ${Math.round(x - cx)},${Math.round(y - cy)} hits ${hit?.tagName ?? "nothing"}`);
                    break;
                }
            }
        }
        window.scrollTo(0, 0);
        return misses;
    });
}

for (const size of SIZES) {
    test.describe(`${size.name} ${size.width}×${size.height}`, () => {
        test.use({ viewport: { width: size.width, height: size.height }, isMobile: size.mobile, hasTouch: size.mobile });

        test("every page: no sideways scrolling, and 44 px touch areas", async ({ page }) => {
            for (const path of PAGES) {
                await page.goto(path);
                if (path === "/play/") await expect(page.getByRole("status").filter({ hasText: "Your move." })).toBeVisible({ timeout: 30_000 });
                else await page.waitForLoadState("networkidle");
                const sideways = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
                expect.soft(sideways, `${path} scrolls sideways`).toBe(0);
                expect.soft(await smallTouchAreas(page), `${path}: controls with a touch area under 44 px`).toEqual([]);
            }
        });

        test("Play: the board is whole, on screen and full size; the controls are in reach", async ({ page }) => {
            await page.goto("/play/");
            await expect(page.getByRole("status").filter({ hasText: "Your move." })).toBeVisible({ timeout: 30_000 });
            const board = (await page.getByRole("group", { name: /Chess board/ }).boundingBox())!;
            const { width: vw, height: vh } = size;
            expect(board.x).toBeGreaterThanOrEqual(0);
            expect(board.y).toBeGreaterThanOrEqual(0);
            expect(board.x + board.width).toBeLessThanOrEqual(vw + 0.5);
            expect(board.y + board.height).toBeLessThanOrEqual(vh + 0.5);
            const landscapePhone = size.mobile && vw > vh && vh <= 600;
            if (!size.mobile) expect(board.width).toBeGreaterThanOrEqual(400);
            else if (landscapePhone) expect(Math.round(board.height)).toBe(vh); // fills the height
            else expect(Math.round(board.width)).toBe(Math.min(vw, 640)); // full width, as on the canvas
            // Undo, Flip, Why?, Resign, New: on screen without scrolling.
            for (const name of ["Undo", "Flip", "Why?", "Resign", "New"]) {
                const box = (await page.getByRole("navigation", { name: "Game controls" }).getByRole("button", { name }).boundingBox())!;
                expect(box.y + box.height, `${name} is on screen`).toBeLessThanOrEqual(vh + 0.5);
            }
        });
    });
}

// The move list on a phone showed its last rows and "14 earlier moves",
// which didn't look tappable and didn't scroll (the user, 2026-12-08). Now
// the list itself scrolls: every move is there, the latest in view.
test.describe("phone 360×800: the move list scrolls", () => {
    test.use({ viewport: { width: 360, height: 800 }, isMobile: true, hasTouch: true });

    test("Analysis: a long game's first move is reached by scrolling the list", async ({ page }) => {
        const pgn = "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O Be7 6. Re1 b5 7. Bb3 d6 8. c3 O-O 9. h3 Nb8 10. d4 Nbd7 11. c4 c6 12. cxb5 axb5 *";
        await page.goto("/analysis/");
        await page.getByLabel("PGN text").fill(pgn);
        await page.getByRole("button", { name: "Analyse game" }).click({ timeout: 30_000 });
        const list = page.getByTestId("move-list");
        await expect(list.getByRole("button", { name: /^Move \d+ for / })).toHaveCount(24);
        const first = list.getByRole("button", { name: "Move 1 for White: e4" });
        const last = list.getByRole("button", { name: "Move 12 for Black: axb5" });
        await expect(last).toBeInViewport();
        await expect(first).not.toBeInViewport();
        const box = (await list.boundingBox())!;
        expect(box.height).toBeLessThan(100); // the canvas's two rows, not the whole game
        await list.evaluate((el) => (el.scrollTop = 0)); // a finger's swipe up the list
        await expect(first).toBeInViewport();
        await first.click();
        await expect(page.getByText("1. e4", { exact: true })).toBeVisible();

        // All moves: the whole game in a sheet over the bottom half (the user's
        // choice); a move there shows its position and the sheet stays open.
        await page.getByRole("button", { name: "All moves" }).click();
        const sheet = page.getByRole("dialog", { name: "All moves" });
        await expect(sheet).toBeVisible();
        // Measured once it has slid up (180 ms; run 48103169239 caught it on the way).
        await expect.poll(async () => Math.round((await sheet.boundingBox())!.y)).toBe(400); // its top: half way
        const s = (await sheet.boundingBox())!;
        expect(Math.round(s.y + s.height)).toBe(800); // at the bottom
        expect(Math.abs(s.height - 400)).toBeLessThan(4); // half the screen
        const lastInSheet = sheet.getByRole("button", { name: "Move 12 for Black: axb5" });
        await lastInSheet.scrollIntoViewIfNeeded();
        await lastInSheet.click();
        await expect(page.getByText("12… axb5", { exact: true }).first()).toBeVisible();
        await expect(sheet).toBeVisible();
        await sheet.getByRole("button", { name: "Close moves" }).click();
        await expect(sheet).toBeHidden();
    });
});
