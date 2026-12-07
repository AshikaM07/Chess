// The installable, offline app (DESIGN.md, Weeks 12-13), in Chromium:
// - installability, in place of Lighthouse's removed PWA category: Chrome's
//   own verdict (Page.getInstallabilityErrors, the check it runs before it
//   offers to install), plus the manifest, its icons and the service worker;
// - offline: once the service worker has the app, with the network off,
//   every page opens cross-origin isolated (the engine's threads need COOP/
//   COEP, which must survive the cache), the engine starts, and a whole game
//   is played and saved.
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { chromium, expect, test as base, type APIRequestContext, type Page } from "@playwright/test";
import { playFullGame } from "./helpers/full-game";

/** Every test fails if the page logs a console error, throws, or a request fails (offline: anything not cached). */
const test = base.extend<{ errors: string[] }>({
    errors: [
        async ({ page }, use) => {
            const errors: string[] = [];
            page.on("console", (m) => {
                if (m.type() === "error") errors.push(`console: ${m.text()} (${m.location().url})`);
            });
            page.on("pageerror", (e) => errors.push(`page: ${e.message}`));
            page.on("requestfailed", (r) => {
                // ERR_ABORTED: a request cut off by navigating away (normal).
                if (r.failure()?.errorText !== "net::ERR_ABORTED") errors.push(`request failed: ${r.url()} (${r.failure()?.errorText})`);
            });
            page.on("response", (r) => {
                if (r.status() >= 400) errors.push(`http ${r.status()}: ${r.url()}`);
            });
            await use(errors);
            expect(errors, "console, page or request errors").toEqual([]);
        },
        { auto: true },
    ],
});

test.skip(({ browserName }) => browserName !== "chromium", "Chromium: installability comes from Chrome's DevTools Protocol");
test.describe.configure({ timeout: 600_000 });

/** Opens Home and waits until the service worker has the whole app and controls the page. */
async function installed(page: Page) {
    await page.goto("/");
    await page.waitForFunction(() => !!navigator.serviceWorker?.controller, null, { timeout: 60_000 });
}

/** A PNG's width and height, from its header. */
async function pngSize(request: APIRequestContext, url: string) {
    const r = await request.get(url);
    expect(r.ok(), url).toBe(true);
    const b = await r.body();
    expect(b.subarray(0, 8).toString("hex"), `${url} is a PNG`).toBe("89504e470d0a1a0a");
    return `${b.readUInt32BE(16)}x${b.readUInt32BE(20)}`;
}

test("installable: Chrome finds nothing in the way", async ({ baseURL }, testInfo) => {
    // A real profile: Chrome never offers to install from an incognito-like
    // one, which every Playwright test context is ("in-incognito").
    const dir = mkdtempSync(join(tmpdir(), "ply-install-"));
    const { channel, viewport, isMobile, hasTouch, deviceScaleFactor, extraHTTPHeaders } = testInfo.project.use;
    const context = await chromium.launchPersistentContext(dir, { channel, viewport, isMobile, hasTouch, deviceScaleFactor, baseURL, extraHTTPHeaders });
    try {
        const page = context.pages()[0] ?? (await context.newPage());
        await installed(page);
        const cdp = await context.newCDPSession(page);
        const manifest = await cdp.send("Page.getAppManifest");
        expect(manifest.errors, "manifest errors").toEqual([]);
        const { installabilityErrors } = await cdp.send("Page.getInstallabilityErrors");
        expect(installabilityErrors, "Chrome's installability errors").toEqual([]);
    } finally {
        await context.close();
        rmSync(dir, { recursive: true, force: true });
    }
});

test("the manifest, its icons and Apple's touch icon", async ({ page, request }) => {
    await page.goto("/");
    const href = await page.locator('link[rel="manifest"]').getAttribute("href");
    expect(href).toBeTruthy();
    const m = await (await request.get(href!)).json();
    expect(m).toMatchObject({ id: "/", name: "Ply", short_name: "Ply", start_url: "/", scope: "/", display: "standalone" });
    expect(m.theme_color).toMatch(/^#[0-9a-f]{6}$/i);
    expect(m.background_color).toMatch(/^#[0-9a-f]{6}$/i);
    expect(m.prefer_related_applications).not.toBe(true);
    const have = new Set<string>();
    for (const icon of m.icons as { src: string; sizes: string; type: string; purpose: string }[]) {
        expect(icon.type).toBe("image/png");
        expect(await pngSize(request, icon.src), icon.src).toBe(icon.sizes);
        have.add(`${icon.purpose} ${icon.sizes}`);
    }
    for (const need of ["any 192x192", "any 512x512", "maskable 192x192", "maskable 512x512"]) expect(have, need).toContain(need);
    const apple = await page.locator('link[rel="apple-touch-icon"]').getAttribute("href");
    expect(await pngSize(request, apple!)).toBe("180x180");
});

// A first visit to Play: the page's engine first, then the service worker,
// which revalidates what the page already has instead of downloading it again.
// Counted by the local server (its request log), so not against a live site.
test("first visit: the engine is downloaded once, and the worker registers after it is ready", async ({ page }) => {
    test.skip(!!process.env.PLY_BASE_URL, "counted by the local server's request log");
    const log = process.env.PLY_SERVE_LOG!;
    const start = readFileSync(log, "utf8").length;
    const lines = () => readFileSync(log, "utf8").slice(start).trim().split(/\r?\n/);
    await page.goto("/play/");
    await expect(page.getByRole("status").filter({ hasText: "Your move." })).toBeVisible({ timeout: 30_000 });
    await page.waitForFunction(() => !!navigator.serviceWorker?.controller, null, { timeout: 60_000 });
    const got = lines();
    const wasm = got.filter((l) => l.startsWith("GET /engine/ply.wasm "));
    expect(wasm, "ply.wasm: one download, then a revalidation (304)").toEqual(["GET /engine/ply.wasm 200", "GET /engine/ply.wasm 304"]);
    const swAt = got.findIndex((l) => l.startsWith("GET /sw.js "));
    expect(swAt, "sw.js requested").toBeGreaterThan(got.indexOf("GET /engine/ply.wasm 200"));
});

test("offline: every page opens, cross-origin isolated, and the engine starts", async ({ page, context }) => {
    await installed(page);
    await context.setOffline(true);
    for (const path of ["/", "/play/", "/analysis/", "/saved/", "/settings/", "/about/"]) {
        await page.goto(path);
        expect(await page.evaluate(() => self.crossOriginIsolated), `${path}: cross-origin isolated offline`).toBe(true);
        await expect(page.getByRole("heading", { level: 1 }).first()).toBeAttached();
    }
    // "/play" without its slash: the worker redirects, as the server would.
    await page.goto("/play");
    await expect(page).toHaveURL(/\/play\/$/);
    await expect(page.getByRole("status").filter({ hasText: "Your move." })).toBeVisible({ timeout: 30_000 });
    expect(await page.evaluate(() => navigator.onLine)).toBe(false);
});

test("offline: a whole game, played and saved", async ({ page, context, viewport }) => {
    test.skip((viewport?.width ?? 0) < 1024, "a whole game at the desktop size (the smoke tests cover the phone)");
    await installed(page);
    await context.setOffline(true);
    const { result } = await playFullGame(page, "white", "tap");
    expect(result).toMatch(/^You win by checkmate/);
    await page.goto("/saved/");
    await expect(page.getByText(/1 game/).first()).toBeVisible();
});

test("a new version: Home offers it, and Reload switches to it", async ({ page, viewport }) => {
    test.skip((viewport?.width ?? 0) >= 1024 || !!process.env.PLY_BASE_URL, "once, at the phone size, against the local export (it edits out/sw.js)");
    await installed(page);
    const before = await page.evaluate(() => caches.keys());
    expect(before.filter((k) => k.startsWith("ply-"))).toHaveLength(1);
    // A new deploy: the same app with a new version.
    const sw = fileURLToPath(new URL("../out/sw.js", import.meta.url));
    const original = readFileSync(sw, "utf8");
    const version = /const VERSION = "([0-9a-f]+)";/.exec(original)![1]!;
    try {
        writeFileSync(sw, original.replace(`const VERSION = "${version}";`, `const VERSION = "${version}-next";`));
        await page.evaluate(() => navigator.serviceWorker.getRegistration().then((r) => r?.update()));
        const toast = page.getByRole("status").filter({ hasText: "Update available" });
        await expect(toast).toBeVisible({ timeout: 30_000 });
        await expect(toast).toContainText("A new version of Ply is ready.");
        await toast.getByRole("button", { name: "Reload" }).click();
        await page.waitForFunction((v) => caches.keys().then((k) => k.includes(`ply-${v}-next`) && !k.includes(`ply-${v}`)), version, { timeout: 30_000 });
        await expect(toast).toBeHidden();
        expect(await page.evaluate(() => self.crossOriginIsolated)).toBe(true);
    } finally {
        writeFileSync(sw, original);
    }
});
