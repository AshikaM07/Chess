import { defineConfig, globalIgnores } from "eslint/config";
import nextVitals from "eslint-config-next/core-web-vitals";
import nextTs from "eslint-config-next/typescript";

export default defineConfig([
    ...nextVitals,
    ...nextTs,
    // Build outputs, and the Emscripten output (ply.js) that is copied in.
    globalIgnores([".next/**", "out/**", "next-env.d.ts", "public/engine/ply.js"]),
]);
