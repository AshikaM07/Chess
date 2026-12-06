// Prints the first-load size of the static export (JS and CSS that
// out/index.html loads, gzipped) and the engine files. Reports only; the
// Weeks 3-5 prediction was 150 KB of JS (LOG.md has the measurement).
import { readFileSync, statSync } from "node:fs";
import { gzipSync } from "node:zlib";

const out = new URL("../out/", import.meta.url);
const html = readFileSync(new URL("index.html", out), "utf8");
const gz = (p) => gzipSync(readFileSync(new URL("." + p, out)), { level: 9 }).length;
const kb = (n) => `${(n / 1024).toFixed(1)} KB`;
const js = [...new Set([...html.matchAll(/src="(\/_next\/static\/[^"]+\.js)"/g)].map((m) => m[1]))];
const css = [...new Set([...html.matchAll(/href="(\/_next\/static\/[^"]+\.css)"/g)].map((m) => m[1]))];
console.log(`first-load JS: ${js.length} files, ${kb(js.reduce((a, p) => a + gz(p), 0))} gzipped`);
console.log(`first-load CSS: ${kb(css.reduce((a, p) => a + gz(p), 0))} gzipped`);
for (const f of ["/engine/ply.wasm", "/engine/ply.js", "/engine/ply-worker.js"]) {
    console.log(`${f}: ${kb(statSync(new URL("." + f, out)).size)} (${kb(gz(f))} gzipped)`);
}
