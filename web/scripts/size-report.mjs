// Prints each page's first-load size in the static export (the JS and CSS
// its HTML loads, gzipped) and the engine files. Reports only.
// Scripts marked noModule are left out: modern browsers never download
// them (Next.js ships its legacy polyfills that way, 38.6 KB gzipped).
import { existsSync, readFileSync, statSync } from "node:fs";
import { gzipSync } from "node:zlib";

const out = new URL("../out/", import.meta.url);
const gz = (p) => gzipSync(readFileSync(new URL("." + p, out)), { level: 9 }).length;
const kb = (n) => `${(n / 1024).toFixed(1)} KB`;
for (const page of ["index.html", "play/index.html", "analysis/index.html", "saved/index.html", "settings/index.html", "about/index.html"]) {
    if (!existsSync(new URL(page, out))) continue;
    const html = readFileSync(new URL(page, out), "utf8");
    const js = [...new Set([...html.matchAll(/<script\b([^>]*)>/gi)].filter((m) => !/\bnomodule\b/i.test(m[1])).map((m) => /src="(\/_next\/static\/[^"]+\.js)"/.exec(m[1])?.[1]).filter(Boolean))];
    const css = [...new Set([...html.matchAll(/href="(\/_next\/static\/[^"]+\.css)"/g)].map((m) => m[1]))];
    console.log(`/${page.replace(/index\.html$/, "")}: first-load JS ${kb(js.reduce((a, p) => a + gz(p), 0))} gzipped (${js.length} files), CSS ${kb(css.reduce((a, p) => a + gz(p), 0))}`);
}
for (const f of ["/engine/ply.wasm", "/engine/ply.js", "/engine/ply-worker.js"]) {
    console.log(`${f}: ${kb(statSync(new URL("." + f, out)).size)} (${kb(gz(f))} gzipped)`);
}
