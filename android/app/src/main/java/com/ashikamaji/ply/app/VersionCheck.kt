package com.ashikamaji.ply.app

import org.json.JSONObject

/**
 * The version check's decisions (DESIGN.md, "The Android app", item 8):
 * Kotlin reads the site's version.json at most once a day and the page says
 * "A newer Ply is available." when the site has more commits than this app's
 * versionCode (CI makes both the commit count on main). Pure; the request
 * itself is in [UpdateChecker].
 */
object VersionCheck {
    const val URL = "https://ply-chess-engine.vercel.app/version.json"
    const val DAY_MS = 24L * 60 * 60 * 1000

    /** A local build has no commit count (versionCode 1): no check, so tests and local builds never show the note. */
    fun enabled(versionCode: Int): Boolean = versionCode > 1

    /** Once a day; a clock set back counts as due. */
    fun due(lastCheckMs: Long, nowMs: Long): Boolean = lastCheckMs <= 0 || nowMs - lastCheckMs >= DAY_MS || nowMs < lastCheckMs

    data class Site(val version: String, val commit: String, val commits: Int) {
        /** As About shows a version, and as the page's update message carries it. */
        val name: String get() = "$version ($commit)"
    }

    /** version.json's fields, or null if it isn't what the site writes. */
    fun parse(json: String): Site? = try {
        val o = JSONObject(json)
        val site = Site(o.getString("version"), o.getString("commit"), o.getInt("commits"))
        site.takeIf { it.commits > 0 && it.version.isNotBlank() && it.commit.matches(Regex("[0-9a-f]{4,40}")) }
    } catch (e: Exception) {
        null
    }

    fun isNewer(site: Site, versionCode: Int): Boolean = site.commits > versionCode
}
