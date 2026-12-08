package com.ashikamaji.ply.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** The asset loader's rules (DESIGN.md, "The app itself"), on a made-up export. */
class AssetPathsTest {
    private val files = setOf(
        "index.html", "404.html", "play/index.html", "play/index.txt", "about/index.html",
        "_next/static/chunks/app.js", "_next/static/css/a.css", "manifest.webmanifest",
        "icons/icon-192.png", "fonts/inter.woff2", "favicon.ico", "logo.svg",
    )
    private fun at(path: String) = AssetPaths.resolve(path, files::contains)

    @Test fun rootIsHome() = assertEquals(AssetPaths.Hit("index.html", 200, "text/html"), at(""))

    @Test fun slashIsHomeToo() = assertEquals("index.html", at("/").file)

    @Test fun folderWithSlash() = assertEquals(AssetPaths.Hit("play/index.html", 200, "text/html"), at("play/"))

    @Test fun folderWithoutSlash() = assertEquals(AssetPaths.Hit("play/index.html", 200, "text/html"), at("play"))

    @Test fun leadingSlashIgnored() = assertEquals("about/index.html", at("/about/").file)

    @Test fun files() {
        assertEquals(AssetPaths.Hit("_next/static/chunks/app.js", 200, "text/javascript"), at("_next/static/chunks/app.js"))
        assertEquals("text/css", at("_next/static/css/a.css").mime)
        assertEquals("application/manifest+json", at("manifest.webmanifest").mime)
        assertEquals("image/png", at("icons/icon-192.png").mime)
        assertEquals("font/woff2", at("fonts/inter.woff2").mime)
        assertEquals("image/x-icon", at("favicon.ico").mime)
        assertEquals("image/svg+xml", at("logo.svg").mime)
    }

    @Test fun nextPrefetchPayloadIsText() = assertEquals(AssetPaths.Hit("play/index.txt", 200, "text/plain"), at("play/index.txt"))

    @Test fun missingIs404Page() {
        assertEquals(AssetPaths.Hit("404.html", 404, "text/html"), at("nope"))
        assertEquals(404, at("nope/").status)
        assertEquals(404, at("saved/").status)  // a folder not in this export
    }

    @Test fun nothingOutsideTheWebContent() {
        assertEquals(404, at("../lib/x86_64/libply.so").status)
        assertEquals(404, at("play/../index.html").status)
        assertEquals(404, at("./index.html").status)
    }

    @Test fun unknownExtensionIsBytes() {
        assertEquals("application/octet-stream", AssetPaths.mimeOf("ply.wasm.br"))
        assertTrue(AssetPaths.isText("text/html"))
        assertTrue(AssetPaths.isText("application/json"))
        assertTrue(!AssetPaths.isText("image/png"))
    }
}
