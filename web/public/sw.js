// Ply's service worker (DESIGN.md, Weeks 12-13): the whole app, cached, so
// it opens instantly and works offline.
//
// scripts/precache.mjs fills in VERSION (a hash of every file's content) and
// PRECACHE (every file of the export) after `next build`; this copy in
// public/ is the template.
//
// - One version at a time: every precached file is served from the active
//   version's cache, online and offline, so a page of one deploy never runs
//   with another deploy's chunks or engine.
// - A new deploy installs into a new cache and waits. The page shows the
//   canvas's "Update available"; its Reload sends "skip-waiting", and the
//   new version takes over (the old cache is deleted).
// - COOP/COEP: the cached responses are the server's own, headers included
//   (the Cache API keeps them), and the worker never builds a document or
//   script response (only a body-less HEAD reply and a slash redirect), so
//   the page stays cross-origin isolated offline (the engine's threads need
//   it). Redirects are never cached.
const VERSION = "__PLY_VERSION__";
const PRECACHE = /* __PLY_PRECACHE__ */ [];
const CACHE = `ply-${VERSION}`;

self.addEventListener("install", (event) => {
    event.waitUntil(
        (async () => {
            const cache = await caches.open(CACHE);
            // Checked with the server, never taken unchecked from the HTTP
            // cache ("no-cache": revalidate). A file the page has just loaded
            // (the engine, on a first visit) comes back as a 304 and is taken
            // from the HTTP cache, not downloaded twice. addAll fails the
            // install if any file fails, so a version is cached whole or not at all.
            await cache.addAll(PRECACHE.map((url) => new Request(url, { cache: "no-cache", redirect: "error" })));
        })(),
    );
});

self.addEventListener("activate", (event) => {
    event.waitUntil(
        (async () => {
            for (const key of await caches.keys()) if (key.startsWith("ply-") && key !== CACHE) await caches.delete(key);
            // The first install takes over the page that installed it, so
            // that visit already works offline.
            await self.clients.claim();
        })(),
    );
});

self.addEventListener("message", (event) => {
    if (event.data === "skip-waiting") self.skipWaiting();
    else if (event.data === "version") event.source?.postMessage({ version: VERSION });
});

/** The cache key for a URL: the path; a page's path ends in "/" (trailingSlash). */
function keyOf(url) {
    let path = url.pathname;
    if (!path.endsWith("/") && !/\.[a-z0-9]+$/i.test(path.slice(path.lastIndexOf("/") + 1))) path += "/";
    return path;
}

self.addEventListener("fetch", (event) => {
    const { request } = event;
    // HEAD too: Next's prefetch asks for each linked page with HEAD first.
    if (request.method !== "GET" && request.method !== "HEAD") return;
    const url = new URL(request.url);
    if (url.origin !== self.location.origin) return;
    const key = keyOf(url);
    if (!PRECACHE.includes(key)) return; // not part of the app: the network, as usual
    // "/play" -> "/play/", as the server does (a redirect needs no COOP/COEP:
    // the page it leads to carries them).
    if (request.mode === "navigate" && url.pathname !== key) {
        event.respondWith(Response.redirect(new URL(key + url.search, url).href, 301));
        return;
    }
    event.respondWith(
        (async () => {
            const cache = await caches.open(CACHE);
            // ignoreSearch: Next adds ?_rsc=... to its segment requests.
            const hit = await cache.match(key, { ignoreSearch: true, ignoreVary: true, ignoreMethod: true });
            if (!hit) return fetch(request);
            // HEAD: the cached headers with no body (a HEAD reply carrying the
            // GET's body never finishes). Not a document, so this is the one
            // response the worker builds; the headers are the server's own.
            if (request.method === "HEAD") return new Response(null, { status: hit.status, statusText: hit.statusText, headers: hit.headers });
            return hit;
        })(),
    );
});
