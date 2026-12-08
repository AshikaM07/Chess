import type { NextConfig } from "next";
import pkg from "./package.json" with { type: "json" };

// Phase 3 (DESIGN.md, "The board and the play page"). The engine uses
// pthreads, so the page must be cross-origin isolated (SharedArrayBuffer).
// `next build` is a static export, which can't send headers: Vercel adds
// them from vercel.json (Weeks 12-13). `next dev` sends them from here.
const exporting = process.env.NODE_ENV === "production";

// The Android app's build (npm run build:android) uses lib/native.ts, the
// bridge to the app, and components/AppUpdate.tsx, its update note; every
// other build gets the .web stand-ins, which do nothing, so the website
// carries none of the app's code or text.
const android = process.env.NEXT_PUBLIC_PLY_TARGET === "android";

const config: NextConfig = {
    reactStrictMode: true,
    turbopack: android
        ? {}
        : {
              resolveAlias: {
                  "@/lib/native": "./lib/native.web.ts",
                  "@/lib/native-hooks": "./lib/native-hooks.web.ts",
                  "@/components/AppUpdate": "./components/AppUpdate.web.tsx",
              },
          },
    // /about/ -> out/about/index.html: works on any static host, not only Vercel.
    trailingSlash: true,
    // Shown on the About page: the app version and the commit it was built from (CI sets GITHUB_SHA).
    env: {
        NEXT_PUBLIC_PLY_VERSION: pkg.version,
        NEXT_PUBLIC_PLY_BUILD: process.env.GITHUB_SHA?.slice(0, 7) ?? "local",
    },
    // Next.js 16 writes an AGENTS.md into the app folder by default; the
    // project keeps its notes in docs/ instead.
    agentRules: false,
    // cpus: at most 2 build workers (the project's low-CPU rule).
    experimental: { agentUpgrade: false, cpus: 2 },
    ...(exporting
        ? { output: "export" }
        : {
              async headers() {
                  return [
                      {
                          source: "/:path*",
                          headers: [
                              { key: "Cross-Origin-Opener-Policy", value: "same-origin" },
                              { key: "Cross-Origin-Embedder-Policy", value: "require-corp" },
                          ],
                      },
                  ];
              },
          }),
};

export default config;
