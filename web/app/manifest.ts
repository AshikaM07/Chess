import type { MetadataRoute } from "next";

// The web app manifest (DESIGN.md, Weeks 12-13): what Chrome needs to offer
// "Install", and how the installed app looks. Icons: scripts/make-icons.mjs.
export const dynamic = "force-static";

export default function manifest(): MetadataRoute.Manifest {
    return {
        id: "/",
        name: "Ply",
        short_name: "Ply",
        description: "A chess engine that runs entirely on your device, offline, and shows you what it is thinking while it plays.",
        start_url: "/",
        scope: "/",
        display: "standalone",
        orientation: "any",
        background_color: "#0d1110",
        theme_color: "#0d1110",
        categories: ["games"],
        icons: [
            { src: "/icons/icon-192.png", sizes: "192x192", type: "image/png", purpose: "any" },
            { src: "/icons/icon-512.png", sizes: "512x512", type: "image/png", purpose: "any" },
            { src: "/icons/maskable-192.png", sizes: "192x192", type: "image/png", purpose: "maskable" },
            { src: "/icons/maskable-512.png", sizes: "512x512", type: "image/png", purpose: "maskable" },
        ],
    };
}
