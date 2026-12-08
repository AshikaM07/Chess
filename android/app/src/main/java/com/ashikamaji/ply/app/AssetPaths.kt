package com.ashikamaji.ply.app

/**
 * Where the app's web content (web/out-android, in the APK under assets/web/)
 * answers a path (DESIGN.md, "The app itself"): the static export's rules,
 * as Vercel and tools/web/serve_export.py apply them.
 *
 * - "/" and "/x/" serve "x/index.html"; "/x" serves the file x, or
 *   "x/index.html" if x is a folder (Next links pages with a trailing
 *   slash, but a typed or old link may lack it).
 * - Anything else: 404.html, status 404.
 * - ".." anywhere: 404 (nothing outside the web content).
 *
 * Pure: [exists] says whether a file is in the web content.
 */
object AssetPaths {
    data class Hit(val file: String, val status: Int, val mime: String)

    fun resolve(path: String, exists: (String) -> Boolean): Hit {
        val p = path.trimStart('/')
        val file = when {
            p.split('/').any { it == ".." || it == "." } -> null
            p.isEmpty() || p.endsWith("/") -> "${p}index.html".takeIf(exists)
            exists(p) -> p
            exists("$p/index.html") -> "$p/index.html"
            else -> null
        }
        return if (file != null) Hit(file, 200, mimeOf(file)) else Hit("404.html", 404, "text/html")
    }

    private val MIME = mapOf(
        "html" to "text/html",
        "js" to "text/javascript",
        "mjs" to "text/javascript",
        "css" to "text/css",
        "json" to "application/json",
        "webmanifest" to "application/manifest+json",
        // Next's prefetch payloads (the React Server Components data for each page).
        "txt" to "text/plain",
        "svg" to "image/svg+xml",
        "png" to "image/png",
        "ico" to "image/x-icon",
        "woff2" to "font/woff2",
        "woff" to "font/woff",
        "map" to "application/json",
    )

    fun mimeOf(file: String): String = MIME[file.substringAfterLast('.', "").lowercase()] ?: "application/octet-stream"

    /** Text is sent as UTF-8; the rest as bytes. */
    fun isText(mime: String): Boolean =
        mime.startsWith("text/") || mime == "application/json" || mime == "application/manifest+json" || mime == "image/svg+xml"
}
