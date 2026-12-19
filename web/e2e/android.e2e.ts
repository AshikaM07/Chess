// The Android app's page in a real browser (DESIGN.md, "The Android app"):
// web/out-android, served without cross-origin isolation (a WebView can't
// have it), with a fake window.PlyNative standing in for the app's bridge.
// Behind the fake, the real engine (WASM in Node) plays the native one's
// part: the same UCI lines in and out. The app itself (Kotlin, the native
// engine) is tested on the emulator; this tests the page's side.
//
//     cd web && npm run build:android && PLY_ANDROID=1 npx playwright test --project=android
import { expect, test as base, type Page } from "@playwright/test";
import { openPage } from "./helpers/ready";
import { nodeWorker } from "../test/node-worker";
import { playFullGame } from "./helpers/full-game";

interface Bridge {
    /** Everything the page sent, in order (UCI lines as "uci ..."). */
    sent: string[];
    /** Save as requests: the file the page asked to save. */
    saves: { name: string; type: string; text: string }[];
    /** Sends a message to the page, as the app would. */
    post(message: string): void;
}

/** The fake bridge: one engine for the whole test, like the app's (it outlives page loads). */
async function fakeBridge(page: Page): Promise<Bridge & { close(): void }> {
    const engine = nodeWorker();
    const bridge = { sent: [] as string[], saves: [] as Bridge["saves"] };
    let queue: string[] = [];
    let timer: ReturnType<typeof setTimeout> | null = null;
    const flush = () => {
        timer = null;
        const batch = queue;
        queue = [];
        void page
            .evaluate((msgs) => {
                const w = window as unknown as { __plyNative?: ((e: { data: unknown }) => void)[] };
                for (const data of msgs) for (const fn of w.__plyNative ?? []) fn({ data });
            }, batch)
            .catch(() => {}); // a page loading: dropped, as the app's WebView would
    };
    const post = (message: string) => {
        queue.push(message);
        timer ??= setTimeout(flush, 2);
    };
    engine.addEventListener("message", (e) => post(`uci ${String(e.data)}`));
    await page.exposeFunction("__plyNativeSend", (message: string) => {
        bridge.sent.push(message);
        if (message.startsWith("uci ")) {
            // (The page never sends quit: checked when the test ends.)
            engine.postMessage(message.slice(4));
        } else if (message.startsWith("save ")) {
            const [, id, ...json] = message.split(" ");
            bridge.saves.push(JSON.parse(json.join(" ")));
            post(`saved ${id} ok`);
        }
    });
    await page.addInitScript(() => {
        const listeners: ((e: { data: unknown }) => void)[] = [];
        const w = window as unknown as Record<string, unknown>;
        w.__plyNative = listeners;
        w.PlyNative = {
            postMessage: (m: string) => void (w.__plyNativeSend as (m: string) => Promise<void>)(m),
            addEventListener: (_type: string, fn: (e: { data: unknown }) => void) => listeners.push(fn),
        };
    });
    return { ...bridge, post, close: () => engine.terminate() };
}

const test = base.extend<{ bridge: Bridge; errors: string[] }>({
    bridge: [
        async ({ page }, use) => {
            const b = await fakeBridge(page);
            await use(b);
            b.close();
            // The app's engine outlives every page: a page leaving only stops its search.
            expect(b.sent, "the page sent quit to the app's engine").not.toContain("uci quit");
        },
        { auto: true },
    ],
    errors: [
        async ({ page }, use) => {
            const errors: string[] = [];
            page.on("console", (m) => {
                if (m.type() === "error") errors.push(`console: ${m.text()}`);
            });
            page.on("pageerror", (e) => errors.push(`page: ${e.message}`));
            page.on("request", (r) => {
                // Nothing of the website's PWA or WASM engine: the app has its own engine and no service worker.
                if (/\/(sw\.js|engine\/|version\.json)/.test(new URL(r.url()).pathname)) errors.push(`request: ${r.url()}`);
            });
            page.on("response", (r) => {
                if (r.status() >= 400) errors.push(`http ${r.status()}: ${r.url()}`);
            });
            await use(errors);
            expect(errors, "console or page errors, or web-only requests").toEqual([]);
        },
        { auto: true },
    ],
});

test("Home: no install, offline or update UI; no service worker", async ({ page, bridge }) => {
    await openPage(page, "/");
    await expect(page.getByRole("button", { name: "Start game" })).toBeEnabled();
    await expect(page.getByText(/Install Ply|Works offline|Update available/)).toHaveCount(0);
    await page.waitForTimeout(1500); // the website would register its worker about now
    expect(await page.evaluate(async () => !!(await navigator.serviceWorker?.getRegistration()))).toBe(false);
    expect(await page.evaluate(() => self.crossOriginIsolated)).toBe(false);
    expect(bridge.sent).toContain("hello");
});

test("Play: the engine answers through the bridge, without cross-origin isolation", async ({ page, bridge }) => {
    await openPage(page, "/play/");
    await expect(page.getByRole("status").filter({ hasText: "Your move." })).toBeVisible({ timeout: 30_000 });
    expect(bridge.sent).toContain("uci uci");
    expect(bridge.sent.some((m) => m.startsWith("uci legalmoves"))).toBe(true);
});

test("a full game through the bridge, then it's in Saved, and Export goes to Save as", async ({ page, bridge }) => {
    test.setTimeout(240_000);
    const game = await playFullGame(page, "white", "tap");
    expect(game.result).toMatch(/You win|Ply wins|Draw/);
    await openPage(page, "/saved/");
    await expect(page.getByText("Saved games are stored in the app. Export them before uninstalling.")).toBeVisible();
    await page.getByRole("button", { name: "Export PGN" }).first().click();
    await expect.poll(() => bridge.saves.length).toBe(1);
    expect(bridge.saves[0]!.name).toMatch(/^ply-.*\.pgn$/);
    expect(bridge.saves[0]!.text).toContain('[White "You"]');
});

test("Settings: the uninstall note; no install section; the theme reaches the app (its system bars)", async ({ page, bridge }) => {
    await openPage(page, "/settings/");
    await expect(page.getByText(/Saved games are stored in the app\. Export them before uninstalling\./)).toBeVisible();
    await expect(page.getByRole("heading", { name: "App", exact: true })).toHaveCount(0);
    // The system's theme first (Playwright's is light), then each change.
    const themes = () => bridge.sent.filter((m) => m.startsWith("theme "));
    await expect.poll(themes).toEqual(["theme light"]);
    await page.getByRole("radiogroup", { name: "Theme" }).getByRole("radio", { name: "Dark" }).click();
    await expect.poll(themes).toEqual(["theme light", "theme dark"]);
    await page.getByRole("radiogroup", { name: "Theme" }).getByRole("radio", { name: "Light" }).click();
    await expect.poll(themes).toEqual(["theme light", "theme dark", "theme light"]);
});

test("the update note when the app's version check finds a newer Ply", async ({ page, bridge }) => {
    await openPage(page, "/");
    await expect(page.getByRole("button", { name: "Start game" })).toBeEnabled();
    await expect.poll(() => bridge.sent.includes("hello")).toBe(true);
    bridge.post("update 0.3.1 (abc1234)");
    await expect(page.getByRole("status").filter({ hasText: "A newer Ply is available." })).toContainText("Ask for the new version.");
});

// The fake bridge runs the website's ply.wasm (no net yet: classic); the
// native default, NNUE 246993, is checked on the emulator (AppTest).
test("/bench/ runs on the bridge's engine: 289924 nodes every run (classic, the WASM build)", async ({ page }) => {
    test.setTimeout(180_000);
    await page.goto("/bench/");
    await expect(page.getByTestId("bench-build")).toContainText("Android app (native engine)");
    const run = page.getByRole("button", { name: "Run bench 5 times" });
    await expect(run).toBeEnabled({ timeout: 30_000 });
    await run.click();
    await expect(page.getByTestId("bench-result")).toContainText("nodes 289924 every run (classic)", { timeout: 150_000 });
});
