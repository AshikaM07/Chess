// Size of each page in the static export, and the budgets (DESIGN.md,
// Weeks 10-11). Prints, per page:
//   - first-load JS: the scripts its HTML loads, gzipped. Scripts marked
//     noModule are left out: modern browsers never download them (Next.js
//     ships its legacy polyfills that way, 38.6 KB gzipped);
//   - total transfer: everything the page downloads to be usable: the
//     HTML, that JS, the CSS, the fonts it preloads, and, on pages whose
//     scripts start the engine (they name ply-worker.js), ply.js,
//     ply-worker.js and ply.wasm. Text and the WASM count gzipped, since
//     hosts compress them; fonts (WOFF2, already compressed) as they are.
// With --check, exits 1 if any number is over its budget in budgets.json.
import { existsSync, readFileSync, statSync } from "node:fs";
import { gzipSync } from "node:zlib";

const out = new URL("../out/", import.meta.url);
const read = (p) => readFileSync(new URL("." + p, out));
const gz = (p) => gzipSync(read(p), { level: 9 }).length;
const kb = (n) => `${(n / 1024).toFixed(1)} KB`;
const ENGINE = ["/engine/ply.js", "/engine/ply-worker.js", "/engine/ply.wasm"];
const PAGES = { "/": "index.html", "/play/": "play/index.html", "/analysis/": "analysis/index.html", "/saved/": "saved/index.html", "/settings/": "settings/index.html", "/about/": "about/index.html" };

const check = process.argv.includes("--check");
const budgets = JSON.parse(readFileSync(new URL("../budgets.json", import.meta.url), "utf8"));
const over = [];
const within = (what, value, limit, unit) => {
    if (limit === undefined) return "";
    if (value > limit) over.push(`${what}: ${unit(value)} is over its budget of ${unit(limit)}`);
    return ` (budget ${unit(limit)})`;
};

for (const [route, file] of Object.entries(PAGES)) {
    if (!existsSync(new URL(file, out))) continue;
    const html = readFileSync(new URL(file, out), "utf8");
    const js = [...new Set([...html.matchAll(/<script\b([^>]*)>/gi)].filter((m) => !/\bnomodule\b/i.test(m[1])).map((m) => /src="(\/_next\/static\/[^"]+\.js)"/.exec(m[1])?.[1]).filter(Boolean))];
    const css = [...new Set([...html.matchAll(/href="(\/_next\/static\/[^"]+\.css)"/g)].map((m) => m[1]))];
    const fonts = [...new Set([...html.matchAll(/<link[^>]*rel="preload"[^>]*href="([^"]+\.woff2)"/g)].map((m) => m[1]))];
    const engine = js.some((p) => read(p).includes("ply-worker"));
    const jsBytes = js.reduce((a, p) => a + gz(p), 0);
    const cssBytes = css.reduce((a, p) => a + gz(p), 0);
    const fontBytes = fonts.reduce((a, p) => a + statSync(new URL("." + p, out)).size, 0);
    const htmlBytes = gzipSync(Buffer.from(html), { level: 9 }).length;
    const engineBytes = engine ? ENGINE.reduce((a, p) => a + gz(p), 0) : 0;
    const total = htmlBytes + jsBytes + cssBytes + fontBytes + engineBytes;
    const b = budgets.pages[route] ?? {};
    console.log(
        `${route}: first-load JS ${kb(jsBytes)}${within(`${route} first-load JS`, jsBytes, b.firstLoadJsKB && b.firstLoadJsKB * 1024, kb)} gzipped (${js.length} files); ` +
            `total transfer ${kb(total)}${within(`${route} total transfer`, total, b.totalTransferKB && b.totalTransferKB * 1024, kb)} ` +
            `= HTML ${kb(htmlBytes)} + JS + CSS ${kb(cssBytes)} + fonts ${kb(fontBytes)}${engine ? ` + engine ${kb(engineBytes)}` : ""}`,
    );
}
for (const f of ENGINE) {
    const size = statSync(new URL("." + f, out)).size;
    const limit = f.endsWith(".wasm") ? within("ply.wasm", size, budgets.wasmBytes, (n) => `${n.toLocaleString("en")} bytes`) : "";
    console.log(`${f}: ${size.toLocaleString("en")} bytes${limit}, ${kb(gz(f))} gzipped`);
}
if (check) {
    if (over.length) {
        console.error(`\nOver budget:\n  ${over.join("\n  ")}`);
        process.exit(1);
    }
    console.log("\nAll sizes within budget (budgets.json).");
}
