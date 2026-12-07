// The Android app's web content (DESIGN.md, "The Android app"): the same
// export built with NEXT_PUBLIC_PLY_TARGET=android, into out-android/. In it
// the engine is the app's native one (lib/native.ts), so there is no WASM
// engine, service worker or version.json. The website's out/ is
// set aside while this builds and put back after.
import { execFileSync } from "node:child_process";
import { existsSync, renameSync, rmSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";

const web = fileURLToPath(new URL("..", import.meta.url));
const out = join(web, "out");
const kept = join(web, "out-web.tmp");
const target = join(web, "out-android");

if (existsSync(kept)) throw new Error("out-web.tmp exists: a previous Android build was interrupted; move it back to out/ first");
const hadOut = existsSync(out);
if (hadOut) renameSync(out, kept);
try {
    const env = { ...process.env, NEXT_PUBLIC_PLY_TARGET: "android" };
    const node = (...args) => execFileSync(process.execPath, args, { cwd: web, env, stdio: "inherit" });
    node(join(web, "node_modules", "next", "dist", "bin", "next"), "build");
    node("scripts/segment-files.mjs");
    // (The manifest stays: Next links it from every page, and a WebView ignores it.)
    for (const f of ["sw.js", "engine", "version.json"]) rmSync(join(out, f), { recursive: true, force: true });
    rmSync(target, { recursive: true, force: true });
    renameSync(out, target);
    console.log("Android web content: out-android/");
} finally {
    if (hadOut) renameSync(kept, out);
}
