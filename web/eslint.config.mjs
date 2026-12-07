import { defineConfig, globalIgnores } from "eslint/config";
import nextVitals from "eslint-config-next/core-web-vitals";
import nextTs from "eslint-config-next/typescript";

export default defineConfig([
    ...nextVitals,
    ...nextTs,
    // chess.js is a devDependency for cross-checking the engine in tests;
    // the app's rules come only from the engine ("legalmoves").
    {
        files: ["**/*.{ts,tsx,js,mjs}"],
        ignores: ["**/*.test.ts", "**/*.test.tsx", "test/**"],
        rules: {
            "no-restricted-imports": [
                "error",
                { paths: [{ name: "chess.js", message: "chess.js is test-only: the app's rules come from the engine (legalmoves)." }] },
            ],
        },
    },
    // Build outputs, and the Emscripten output (ply.js) that is copied in.
    globalIgnores([".next/**", "out/**", "out-android/**", "out-web.tmp/**", "next-env.d.ts", "public/engine/ply.js"]),
]);
