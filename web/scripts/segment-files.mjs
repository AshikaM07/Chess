// After `next build`: gives each prefetch segment file in the static
// export the name the browser asks for.
//
// Next.js 16.5 writes a page's segment data as a nested file,
// out/play/__next.play/__PAGE__.txt, but its client prefetches the dotted
// name, /play/__next.play.__PAGE__.txt. On a plain static host that is a
// 404 on every link prefetch (found by the Playwright smoke tests,
// Weeks 10-11): navigation still works, through a full page load. This
// copies each nested file to its dotted name, so prefetching works on any
// static host. The nested file stays.
import { copyFileSync, existsSync, readdirSync, statSync } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const out = fileURLToPath(new URL("../out/", import.meta.url));
let copied = 0;

function walk(dir) {
    for (const name of readdirSync(dir)) {
        const full = path.join(dir, name);
        if (!statSync(full).isDirectory()) continue;
        if (name === "_next") continue;  // the static chunks: nothing to do
        if (name.startsWith("__next.")) flatten(full, dir, name);
        else walk(full);
    }
}

/** out/x/__next.seg/a/b.txt → out/x/__next.seg.a.b.txt */
function flatten(segDir, parent, prefix) {
    for (const name of readdirSync(segDir)) {
        const full = path.join(segDir, name);
        if (statSync(full).isDirectory()) flatten(full, parent, `${prefix}.${name}`);
        else {
            const target = path.join(parent, `${prefix}.${name}`);
            if (!existsSync(target)) {
                copyFileSync(full, target);
                copied++;
            }
        }
    }
}

if (!existsSync(out)) {
    console.error("no out/ to fix: run next build first");
    process.exit(1);
}
walk(out);
console.log(`segment files: ${copied} copied to the names the browser prefetches`);
