// The app icons (DESIGN.md, Weeks 12-13), rendered from the canvas's logo
// (app/icon.svg) by a browser, so the PNGs match the SVG exactly. Run once
// when the logo changes; the PNGs are committed (the build needs no browser).
//
//     node scripts/make-icons.mjs
//
// "any": the logo as it is (rounded corners, transparent outside them).
// "maskable" and Apple's touch icon: the same art on a full square, as the
// launcher or iOS cuts its own shape. The logo's furthest corner is 22.6
// units from the centre of its 64, inside the maskable safe zone (25.6).
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { chromium } from "@playwright/test";

const logo = readFileSync(new URL("../app/icon.svg", import.meta.url), "utf8");
const square = logo.replace(/ rx="[\d.]+"/, "");
if (square === logo) throw new Error("app/icon.svg: no rounded background rect found");

const icons = [
    ["icon-192.png", 192, logo],
    ["icon-512.png", 512, logo],
    ["maskable-192.png", 192, square],
    ["maskable-512.png", 512, square],
    ["../../app/apple-icon.png", 180, square], // Next's file convention: <link rel="apple-touch-icon">
];

const browser = await chromium.launch({ channel: process.env.CI ? undefined : "msedge" });
try {
    const page = await browser.newPage();
    for (const [name, size, svg] of icons) {
        await page.setViewportSize({ width: size, height: size });
        const sized = svg.replace("<svg ", `<svg width="${size}" height="${size}" `);
        await page.setContent(`<!doctype html><style>html,body{margin:0;background:transparent}svg{display:block}</style>${sized}`);
        await page.screenshot({ path: fileURLToPath(new URL(`../public/icons/${name}`, import.meta.url)), omitBackground: true });
        console.log(`${name.startsWith("../") ? name.slice(6) : `public/icons/${name}`}: ${size}x${size}`);
    }
} finally {
    await browser.close();
}
