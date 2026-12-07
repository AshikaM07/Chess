// After `next build`: out/version.json, which the Android app's version check
// reads once a day (DESIGN.md, "The Android app", version check):
//   {"version": "0.3.0", "commit": "abc1234", "commits": 412}
// "commits" is the number of commits on main, the same number CI gives the
// app as its versionCode, so the app compares two integers. Not in the
// service worker's precache (scripts/precache.mjs leaves it out): the web app
// never reads it.
import { execFileSync } from "node:child_process";
import { writeFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import pkg from "../package.json" with { type: "json" };

const git = (...args) => execFileSync("git", args, { encoding: "utf8" }).trim();

let commits = null;
let commit = process.env.GITHUB_SHA?.slice(0, 7) ?? null;
try {
    // A shallow clone counts only what it fetched: wrong, so refuse it in CI.
    if (git("rev-parse", "--is-shallow-repository") === "true") {
        if (process.env.CI) throw new Error("version.json: the checkout is shallow (fetch-depth: 0 is needed for the commit count)");
    } else {
        commits = Number(git("rev-list", "--count", "HEAD"));
    }
    commit ??= git("rev-parse", "--short=7", "HEAD");
} catch (e) {
    if (process.env.CI) throw e;
}

const out = fileURLToPath(new URL("../out/version.json", import.meta.url));
writeFileSync(out, JSON.stringify({ version: pkg.version, commit: commit ?? "local", commits }) + "\n");
console.log(`version.json: ${pkg.version}, ${commit ?? "local"}, ${commits ?? "no"} commits`);
