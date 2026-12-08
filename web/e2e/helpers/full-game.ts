// One full game through Play's UI against the real engine, shared by the
// full-game tests (game.e2e.ts) and the offline test (pwa.e2e.ts).
//
// The test's moves come from a second Ply in Node at depth 8 (the helper
// engine), against Ply on Easy in the page. Ply's moves are read from the
// page's move list (SAN, turned into UCI by the helper's fromsan), so the
// test only sees what a player sees.
import { expect, type Page } from "@playwright/test";
import { PlyEngine } from "../../lib/ply-engine";
import { nodeWorker } from "../../test/node-worker";

const MAX_PLIES = 240;
const UCI = /^[a-h][1-8][a-h][1-8][qrbn]?$/;

async function center(page: Page, sq: string) {
    const box = (await page.locator(`button[data-square="${sq}"]`).boundingBox())!;
    return { x: box.x + box.width / 2, y: box.y + box.height / 2 };
}

export async function makeMove(page: Page, uci: string, how: "tap" | "drag") {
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
/** The move list's moves, all in the page (on a phone it scrolls, earlier moves above). */
const listed = (page: Page) => ({
    count: () => moveButtons(page).count(),
    nth: (i: number) => moveButtons(page).nth(i),
});

export interface FullGame {
    /** The status line at the end ("You win by checkmate..."). */
    result: string;
    moves: string[];
    /** Promotions made by the test side (through the picker). */
    promotions: number;
}

/**
 * Starts a game from Home (as `side`, Ply on Easy, no clock) and plays it to
 * the end, moving by tapping or dragging. The page must be able to reach "/".
 */
export async function playFullGame(page: Page, side: "white" | "black", how: "tap" | "drag"): Promise<FullGame> {
    const helper = new PlyEngine(nodeWorker());
    try {
        await helper.init();
        // Every message between Play and the engine's worker, the last 300, so a
        // stalled game can say what was sent and what came back.
        await page.addInitScript(() => {
            const log: string[] = ((window as unknown as { __plyLog: string[] }).__plyLog = []);
            const add = (s: string) => {
                log.push(`${performance.now().toFixed(1)} ${s}`);
                if (log.length > 300) log.shift();
            };
            const send = Worker.prototype.postMessage;
            Worker.prototype.postMessage = function (this: Worker, m: unknown, ...rest: unknown[]) {
                if (typeof m === "string") add(`> ${m}`);
                return (send as (...a: unknown[]) => void).call(this, m, ...rest);
            };
            const listen = Worker.prototype.addEventListener;
            Worker.prototype.addEventListener = function (this: Worker, type: string, fn: EventListenerOrEventListenerObject | null, ...rest: unknown[]) {
                if (type === "message" && typeof fn === "function") {
                    const orig = fn;
                    fn = (e: Event) => {
                        const d = (e as MessageEvent).data;
                        if (typeof d === "string" && !d.startsWith("info ")) add(`< ${d}`);
                        return orig(e);
                    };
                }
                return (listen as (...a: unknown[]) => void).call(this, type, fn, ...rest);
            };
        });
        const traffic = async () => (await page.evaluate(() => (window as unknown as { __plyLog?: string[] }).__plyLog ?? [])).slice(-40).join("\n");
        await page.goto("/");
        await page.getByRole("radiogroup", { name: "Play as" }).getByRole("radio", { name: side === "white" ? "White" : "Black" }).click();
        await page.getByRole("radiogroup", { name: "Engine strength" }).getByRole("radio", { name: "Easy" }).click();
        await page.getByRole("radiogroup", { name: "Clock" }).getByRole("radio", { name: "Off" }).click();
        await page.getByRole("button", { name: "Start game" }).click();
        await expect(page).toHaveURL(/\/play\/$/);
        // At a phone size the move list is behind the sheet's Moves tab (the
        // desktop layout shows it beside the board): open it, as a player would.
        // Tapped until it is selected: a tap before Play has hydrated does
        // nothing (run 48106702208, WebKit: the game went on behind the
        // Thinking tab and the move count stayed 0).
        await expect(page.getByRole("status").filter({ hasText: /Your move|Ply is thinking/ })).toBeVisible({ timeout: 60_000 });
        const movesTab = page.getByRole("tab", { name: "Moves" });
        if (await movesTab.isVisible()) {
            await expect(async () => {
                await movesTab.click();
                await expect(movesTab).toHaveAttribute("aria-selected", "true", { timeout: 1000 });
            }).toPass({ timeout: 15_000 });
        }

        // The status line, read as text: once the game-over modal opens, the
        // page behind it is inert and out of reach of role queries.
        const statusText = async () => (await page.locator('[role="status"]').first().textContent()) ?? "";
        const yourMove = page.getByRole("status").filter({ hasText: /Your move/ });
        const gameOver = page.getByRole("dialog").filter({ hasText: /You win|Ply wins|Draw/i });
        const moves: string[] = [];
        let promotions = 0;
        while (moves.length < MAX_PLIES) {
            try {
                await expect(yourMove.or(gameOver)).toBeVisible({ timeout: 60_000 });
            } catch (e) {
                throw new Error(`stalled after ${moves.length} plies; the engine's last messages:\n${await traffic()}\n${(e as Error).message}`);
            }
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
        await expect(gameOver).toBeVisible();
        // The game is saved on the device in the background; the window's
        // Analyse button appears once it is (leaving at once could beat it).
        // It waits for every move's SAN: a move still shown in UCI is the one missing.
        const missingSan = async () => {
            const n = await listed(page).count();
            const out: string[] = [];
            for (let i = 0; i < n; i++) {
                const label = (await listed(page).nth(i).getAttribute("aria-label"))!;
                if (UCI.test(label.slice(label.indexOf(": ") + 2))) out.push(`ply ${i + 1}: ${label}`);
            }
            return out;
        };
        const analyse = gameOver.getByRole("button", { name: "Analyse" });
        try {
            await expect(analyse).toBeVisible({ timeout: 10_000 });
        } catch (e) {
            await page.keyboard.press("Escape"); // close the window to read the move list
            const n = await listed(page).count();
            const last: string[] = [];
            for (let i = Math.max(0, n - 4); i < n; i++) last.push((await listed(page).nth(i).getAttribute("aria-label"))!);
            throw new Error(`the game wasn't saved; moves without SAN: ${JSON.stringify(await missingSan())}; the last moves listed: ${JSON.stringify(last)}; the engine's last messages:\n${await traffic()}\n${(e as Error).message}`);
        }
        return { result, moves, promotions };
    } finally {
        helper.quit();
    }
}
