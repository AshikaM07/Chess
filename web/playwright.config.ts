// Playwright: the app in a real browser (DESIGN.md, Weeks 10-11).
//
// Tests the static export (web/out, with the engine in it), served by
// tools/web/serve_export.py --local (127.0.0.1 only; COOP/COEP, which
// the engine's threads need). Locally the installed Edge runs the tests,
// one worker at a time (low CPU); CI uses Playwright's Chromium.
//
//     npm run engine:fetch && npm run build && npm run e2e
//
// Test files are *.e2e.ts, so Vitest (which takes *.test.* and *.spec.*)
// never picks them up.
import { tmpdir } from "node:os";
import { join } from "node:path";
import { defineConfig } from "@playwright/test";

const PORT = 8123;
// After a deploy (DESIGN.md Weeks 12-13): PLY_BASE_URL=https://... runs the
// tests against the live site instead of the local export.
const LIVE = process.env.PLY_BASE_URL;
// The local server's request log (tools/web/serve_export.py), which the
// download-count test reads; set here, so the tests see the same path.
process.env.PLY_SERVE_LOG ??= join(tmpdir(), `ply-serve-${PORT}.log`);
// Previews sit behind Vercel Authentication: CI passes the project's
// automation bypass, which also sets a cookie, so the service worker's own
// requests get through too.
const BYPASS = LIVE && process.env.VERCEL_AUTOMATION_BYPASS_SECRET;
const python = process.platform === "win32" ? "python" : "python3";
// The Android app's page (web/out-android) with a fake bridge in the test
// (e2e/android.e2e.ts): PLY_ANDROID=1, after npm run build:android.
const ANDROID_PORT = 8124;
const ANDROID = !LIVE && !!process.env.PLY_ANDROID;

export default defineConfig({
    testDir: "e2e",
    testMatch: "**/*.e2e.ts",
    workers: 1,
    fullyParallel: false,
    retries: 0,
    forbidOnly: !!process.env.CI,
    timeout: 60_000,
    reporter: process.env.CI ? [["list"], ["html", { open: "never" }]] : "list",
    use: {
        baseURL: LIVE ?? `http://127.0.0.1:${PORT}`,
        extraHTTPHeaders: BYPASS ? { "x-vercel-protection-bypass": BYPASS, "x-vercel-set-bypass-cookie": "true" } : undefined,
        channel: process.env.CI ? undefined : "msedge",
        screenshot: "only-on-failure",
        trace: "retain-on-failure",
    },
    projects: [
        // A small Android phone: CSS 360×640, touch, mobile viewport.
        { name: "phone", testIgnore: ["**/layout.e2e.ts", "**/android.e2e.ts"], use: { viewport: { width: 360, height: 640 }, deviceScaleFactor: 2, isMobile: true, hasTouch: true } },
        { name: "desktop", testIgnore: ["**/layout.e2e.ts", "**/android.e2e.ts"], use: { viewport: { width: 1280, height: 800 } } },
        // Seven screen sizes, set by the tests themselves.
        { name: "layout", testMatch: "**/layout.e2e.ts" },
        // A phone's size (Pixel 7: CSS 412×915), the page the app's WebView
        // loads, the engine behind a fake bridge.
        ...(ANDROID
            ? [{ name: "android", testMatch: "**/android.e2e.ts", use: { baseURL: `http://127.0.0.1:${ANDROID_PORT}`, viewport: { width: 412, height: 915 }, deviceScaleFactor: 2.625, isMobile: true, hasTouch: true } }]
            : []),
        // Safari's engine (WebKit) at an iPhone's size, with touch: CI only
        // (PLY_WEBKIT=1, its own step). The smoke tests and one full game
        // as White, tapping. Not real Safari on a real iPhone, but the same
        // engine's threads, IndexedDB and touch handling.
        ...(process.env.PLY_WEBKIT
            ? [{ name: "iphone", testMatch: ["**/smoke.e2e.ts", "**/game.e2e.ts"], use: { browserName: "webkit" as const, channel: undefined, viewport: { width: 390, height: 844 }, deviceScaleFactor: 3, isMobile: true, hasTouch: true } }]
            : []),
    ],
    webServer: LIVE
        ? undefined
        : [
              {
                  command: `${python} ../tools/web/serve_export.py ${PORT} --local`,
                  url: `http://127.0.0.1:${PORT}/`,
                  reuseExistingServer: !process.env.CI,
                  env: { PLY_SERVE_LOG: process.env.PLY_SERVE_LOG },
                  timeout: 30_000,
              },
              ...(ANDROID
                  ? [{ command: `${python} ../tools/web/serve_export.py ${ANDROID_PORT} --local --android`, url: `http://127.0.0.1:${ANDROID_PORT}/`, reuseExistingServer: !process.env.CI, timeout: 30_000 }]
                  : []),
          ],
});
