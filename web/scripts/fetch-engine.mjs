// Downloads the engine (ply.js, ply.wasm) from the latest successful CI
// build on main into public/engine/. There is no local Emscripten: WASM
// builds run only on CI (.github/workflows/wasm.yml). Needs the gh CLI,
// logged in.
//
//   npm run engine:fetch [-- <run id>]
import { execFileSync } from "node:child_process";
import { copyFileSync, mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const dest = fileURLToPath(new URL("../public/engine/", import.meta.url));
const gh = (...args) => execFileSync("gh", args, { encoding: "utf8" }).trim();

const run =
    process.argv[2] ??
    gh("run", "list", "--workflow", "wasm.yml", "--branch", "main", "--status", "success", "--limit", "1",
       "--json", "databaseId", "-q", ".[0].databaseId");
if (!run) throw new Error("no successful wasm.yml run on main");
const tmp = mkdtempSync(path.join(tmpdir(), "ply-engine-"));
try {
    gh("run", "download", run, "-n", "ply-wasm", "-D", tmp);
    for (const f of ["ply.js", "ply.wasm"]) copyFileSync(path.join(tmp, f), path.join(dest, f));
    console.log(`engine from CI run ${run} -> ${dest}`);
} finally {
    rmSync(tmp, { recursive: true, force: true });
}
