package com.ashikamaji.ply.app

import android.content.Context
import java.net.HttpURLConnection
import java.net.URL

/**
 * The version check's request (DESIGN.md, item 8): one GET of version.json,
 * at most once a day, off the main thread; nothing is sent but the request
 * itself. The answer is kept, so the note shows on later launches without a
 * new request, and disappears once this app is as new as the site.
 */
class UpdateChecker(context: Context, private val versionCode: Int, private val release: Boolean) {
    /** Release builds with a commit count only: debug builds (tests, the emulator) never ask. */
    private val enabled = release && VersionCheck.enabled(versionCode)

    private val prefs = context.getSharedPreferences("version-check", Context.MODE_PRIVATE)

    /** The newer version's name if the last answer said there is one. */
    fun known(): String? {
        val commits = prefs.getInt("commits", 0)
        val name = prefs.getString("name", null)
        return name?.takeIf { enabled && commits > versionCode }
    }

    /** Checks if a day has passed; [onNewer] (on the checking thread) when the site is newer. */
    fun checkIfDue(nowMs: Long = System.currentTimeMillis(), onNewer: (String) -> Unit) {
        if (!enabled) return
        if (!VersionCheck.due(prefs.getLong("last", 0), nowMs)) return
        Thread({
            val site = fetch()?.let(VersionCheck::parse) ?: return@Thread  // offline, or not the site's file: try next launch
            prefs.edit()
                .putLong("last", nowMs)
                .putInt("commits", site.commits)
                .putString("name", site.name)
                .apply()
            if (VersionCheck.isNewer(site, versionCode)) onNewer(site.name)
        }, "ply-version-check").apply {
            isDaemon = true
            start()
        }
    }

    private fun fetch(): String? = try {
        val c = URL(VersionCheck.URL).openConnection() as HttpURLConnection
        c.connectTimeout = 10_000
        c.readTimeout = 10_000
        c.useCaches = false
        c.instanceFollowRedirects = false
        c.setRequestProperty("User-Agent", "Ply-Android")
        try {
            if (c.responseCode != 200) null else c.inputStream.use { s -> String(s.readNBytesCompat(64 * 1024), Charsets.UTF_8) }
        } finally {
            c.disconnect()
        }
    } catch (e: Exception) {
        null
    }

    private fun java.io.InputStream.readNBytesCompat(max: Int): ByteArray {
        val out = java.io.ByteArrayOutputStream()
        val buf = ByteArray(8192)
        while (out.size() < max) {
            val n = read(buf, 0, minOf(buf.size, max - out.size()))
            if (n < 0) break
            out.write(buf, 0, n)
        }
        return out.toByteArray()
    }
}
