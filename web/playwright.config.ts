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
import { defineConfig } from "@playwright/test";

const PORT = 8123;
const python = process.platform === "win32" ? "python" : "python3";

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
        baseURL: `http://127.0.0.1:${PORT}`,
        channel: process.env.CI ? undefined : "msedge",
        screenshot: "only-on-failure",
        trace: "retain-on-failure",
    },
    projects: [
        // A small Android phone: CSS 360×640, touch, mobile viewport.
        { name: "phone", testIgnore: "**/layout.e2e.ts", use: { viewport: { width: 360, height: 640 }, deviceScaleFactor: 2, isMobile: true, hasTouch: true } },
        { name: "desktop", testIgnore: "**/layout.e2e.ts", use: { viewport: { width: 1280, height: 800 } } },
        // Seven screen sizes, set by the tests themselves.
        { name: "layout", testMatch: "**/layout.e2e.ts" },
    ],
    webServer: {
        command: `${python} ../tools/web/serve_export.py ${PORT} --local`,
        url: `http://127.0.0.1:${PORT}/`,
        reuseExistingServer: !process.env.CI,
        timeout: 30_000,
    },
});
