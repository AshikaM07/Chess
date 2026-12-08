package com.ashikamaji.ply.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The version check's decisions (DESIGN.md, item 8). */
class VersionCheckTest {
    private val day = VersionCheck.DAY_MS

    @Test fun localBuildsNeverCheck() {
        assertFalse(VersionCheck.enabled(1))
        assertTrue(VersionCheck.enabled(226))
    }

    @Test fun onceADay() {
        assertTrue(VersionCheck.due(0, 1_000))  // never checked
        assertFalse(VersionCheck.due(10 * day, 10 * day + day - 1))
        assertTrue(VersionCheck.due(10 * day, 11 * day))
        assertTrue(VersionCheck.due(10 * day, 9 * day))  // the clock went back
    }

    @Test fun readsTheSitesFile() {
        val site = VersionCheck.parse("""{"version":"0.3.0","commit":"6fdd2b2","commits":225}""")
        assertEquals(VersionCheck.Site("0.3.0", "6fdd2b2", 225), site)
        assertEquals("0.3.0 (6fdd2b2)", site!!.name)
    }

    @Test fun refusesAnythingElse() {
        assertNull(VersionCheck.parse("<html>Vercel login</html>"))
        assertNull(VersionCheck.parse("""{"version":"0.3.0","commit":"6fdd2b2"}"""))
        assertNull(VersionCheck.parse("""{"version":"0.3.0","commit":"<b>hi</b>","commits":225}"""))
        assertNull(VersionCheck.parse("""{"version":"","commit":"6fdd2b2","commits":225}"""))
        assertNull(VersionCheck.parse("""{"version":"0.3.0","commit":"6fdd2b2","commits":0}"""))
    }

    @Test fun newerMeansMoreCommits() {
        val site = VersionCheck.Site("0.3.0", "6fdd2b2", 225)
        assertTrue(VersionCheck.isNewer(site, 224))
        assertFalse(VersionCheck.isNewer(site, 225))
        assertFalse(VersionCheck.isNewer(site, 230))
    }
}
