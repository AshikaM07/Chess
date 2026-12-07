// Lighthouse on the main pages (DESIGN.md, Weeks 10-11): the mobile
// preset with simulated throttling, Lighthouse's "cheap Android over slow
// 4G" (a 4x CPU slowdown, about 1.6 Mbps with 150 ms latency). Each page
// runs RUNS times; the median of each number counts. With --check, exits 1
// if a median is over its budget in budgets.json (lighthouse.*; a page's
// own limits in lighthouse.pages replace those, for that page only).
//
// Needs the export served on BASE (tools/web/serve_export.py, which sends
// the COOP/COEP headers the engine needs). The browser is started by
// Playwright, as for the browser tests: its Chromium on CI, Edge locally.
//
//     node scripts/lighthouse.mjs [--check] [--runs 3] [--pages /,/play/]
import { readFileSync, writeFileSync } from "node:fs";
import { chromium } from "@playwright/test";
import lighthouse from "lighthouse";

const arg = (name, fallback) => {
    const i = process.argv.indexOf(name);
    return i > 0 ? process.argv[i + 1] : fallback;
};
const BASE = process.env.BASE ?? "http://127.0.0.1:8123";
const RUNS = Number(arg("--runs", "3"));
const PAGES = arg("--pages", "/,/play/,/analysis/,/saved/").split(",");
const check = process.argv.includes("--check");
const budgets = JSON.parse(readFileSync(new URL("../budgets.json", import.meta.url), "utf8")).lighthouse ?? {};

const median = (xs) => {
    const s = [...xs].sort((a, b) => a - b);
    return s[Math.floor(s.length / 2)];
};

const PORT = 9333;
const browser = await chromium.launch({ channel: process.env.CI ? undefined : "msedge", args: [`--remote-debugging-port=${PORT}`] });
const results = {};
const over = [];
try {
    for (const path of PAGES) {
        const runs = [];
        for (let i = 0; i < RUNS; i++) {
            // Default config: the mobile preset with simulated throttling.
            const r = await lighthouse(BASE + path, { port: PORT, output: "json", logLevel: "error", onlyCategories: ["performance"] });
            const a = r.lhr.audits;
            runs.push({
                score: Math.round(r.lhr.categories.performance.score * 100),
                fcpMs: a["first-contentful-paint"].numericValue,
                lcpMs: a["largest-contentful-paint"].numericValue,
                tbtMs: a["total-blocking-time"].numericValue,
                cls: a["cumulative-layout-shift"].numericValue,
                siMs: a["speed-index"].numericValue,
                transferKB: a["total-byte-weight"].numericValue / 1024,
            });
        }
        const m = Object.fromEntries(Object.keys(runs[0]).map((k) => [k, median(runs.map((x) => x[k]))]));
        results[path] = { median: m, runs };
        console.log(
            `${path}: performance ${m.score}, FCP ${Math.round(m.fcpMs)} ms, LCP ${Math.round(m.lcpMs)} ms, TBT ${Math.round(m.tbtMs)} ms, ` +
                `CLS ${m.cls.toFixed(3)}, Speed Index ${Math.round(m.siMs)} ms, transferred ${m.transferKB.toFixed(1)} KB (median of ${RUNS}; scores ${runs.map((x) => x.score).join(", ")})`,
        );
        const { pages: perPage = {}, ...shared } = budgets;
        for (const [key, limit] of Object.entries({ ...shared, ...(perPage[path] ?? {}) })) {
            if (m[key] !== undefined && m[key] > limit) over.push(`${path} ${key}: ${Math.round(m[key] * 1000) / 1000} is over its budget of ${limit}`);
        }
    }
} finally {
    await browser.close();
}
writeFileSync(new URL("../lighthouse-summary.json", import.meta.url), JSON.stringify(results, null, 2));
if (check) {
    if (over.length) {
        console.error(`\nOver budget:\n  ${over.join("\n  ")}`);
        process.exit(1);
    }
    console.log(`\nAll Lighthouse medians within budget (budgets.json: ${JSON.stringify(budgets)}).`);
}
