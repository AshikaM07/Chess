// After `next build`: fills in out/sw.js (from public/sw.js) with the list of
// every file the app is made of and a version hash of their contents
// (DESIGN.md, Weeks 12-13). A new deploy that changes any file gets a new
// version, so the service worker installs it and the page offers "Update
// available".
//
// Keys are the paths the browser asks for: a page's index.html is its
// directory ("/play/"), with trailingSlash.
import { createHash } from "node:crypto";
import { readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { join, relative, sep } from "node:path";
import { fileURLToPath } from "node:url";
import { gzipSync } from "node:zlib";

const OUT = fileURLToPath(new URL("../out", import.meta.url));
const SW = join(OUT, "sw.js");

const files = [];
(function walk(dir) {
    for (const name of readdirSync(dir)) {
        const full = join(dir, name);
        if (statSync(full).isDirectory()) walk(full);
        else files.push(relative(OUT, full).split(sep).join("/"));
    }
})(OUT);

const keyOf = (path) => (path === "index.html" ? "/" : path.endsWith("/index.html") ? `/${path.slice(0, -"index.html".length)}` : `/${path}`);
// Scripts marked noModule (Next's legacy polyfills) are left out: modern
// browsers never load them, and a browser that did would fetch them online.
const noModule = new Set();
for (const f of files.filter((f) => f.endsWith(".html"))) {
    for (const m of readFileSync(join(OUT, f), "utf8").matchAll(/<script\b([^>]*)>/gi)) {
        const src = /\bnomodule\b/i.test(m[1]) && /src="\/([^"]+\.js)"/.exec(m[1])?.[1];
        if (src) noModule.add(src);
    }
}
const app = files.filter((f) => f !== "sw.js" && f !== "version.json" && !f.endsWith(".map") && !noModule.has(f)).sort();
const hash = createHash("sha256");
let gz = 0;
for (const f of app) {
    const bytes = readFileSync(join(OUT, f));
    hash.update(f).update("\0").update(bytes);
    gz += /\.(woff2|png)$/.test(f) ? bytes.length : gzipSync(bytes, { level: 6 }).length;
}
const version = hash.digest("hex").slice(0, 16);
const keys = app.map(keyOf);

let sw = readFileSync(SW, "utf8");
const filled = sw.replace('"__PLY_VERSION__"', JSON.stringify(version)).replace("/* __PLY_PRECACHE__ */ []", JSON.stringify(keys));
if (filled === sw || filled.includes("__PLY_")) throw new Error("out/sw.js: placeholders not found (is public/sw.js the template?)");
writeFileSync(SW, filled);
console.log(`service worker: version ${version}, ${keys.length} files (${noModule.size} noModule left out), ${(gz / 1024).toFixed(1)} KB as sent (gzipped; fonts and PNGs as they are)`);
