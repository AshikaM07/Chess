package com.ashikamaji.ply.app

import android.content.pm.ActivityInfo
import android.util.Log
import androidx.lifecycle.Lifecycle
import androidx.test.core.app.ActivityScenario
import androidx.test.espresso.Espresso.pressBack
import androidx.test.espresso.web.sugar.Web.onWebView
import androidx.test.espresso.web.webdriver.DriverAtoms.findElement
import androidx.test.espresso.web.webdriver.DriverAtoms.webClick
import androidx.test.espresso.web.webdriver.Locator
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertSame
import org.junit.Assert.fail
import org.junit.Test
import org.junit.runner.RunWith
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/**
 * The app on the emulator (DESIGN.md, "The app itself"): the web content
 * from the APK, the engine through the bridge, and the Android behaviour
 * around them. One long test, in order, so the emulator boots once and each
 * step starts where the last one left the app. Espresso-Web taps the page;
 * JavaScript reads it.
 */
@RunWith(AndroidJUnit4::class)
class AppTest {
    private lateinit var scenario: ActivityScenario<MainActivity>

    private fun log(msg: String) = Log.i("PlyAppTest", msg)

    /** Runs [script] in the page; its result as JSON ("true", "\"text\"", "null"). */
    private fun js(script: String): String {
        val latch = CountDownLatch(1)
        var out = "null"
        scenario.onActivity { a -> a.webView.evaluateJavascript(script) { r -> out = r ?: "null"; latch.countDown() } }
        if (!latch.await(10, TimeUnit.SECONDS)) fail("the page didn't answer: $script")
        return out
    }

    private fun waitUntil(what: String, timeoutMs: Long, condition: String) {
        val end = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < end) {
            if (js("(function(){try{return !!($condition)}catch(e){return false}})()") == "true") {
                log("ok $what")
                return
            }
            Thread.sleep(250)
        }
        fail("timed out after $timeoutMs ms: $what. The page: ${js("location.pathname + ' | ' + document.body.innerText.slice(0, 300)")}")
    }

    /** Output of a shell command on the device (diagnostics). */
    private fun shell(cmd: String): String {
        val pfd = InstrumentationRegistry.getInstrumentation().uiAutomation.executeShellCommand(cmd)
        return android.os.ParcelFileDescriptor.AutoCloseInputStream(pfd).bufferedReader().use { it.readText() }
    }

    /**
     * Espresso needs the app's window to have focus (run 48008571423: it
     * never got it, so the first tap waited 10 s and failed). Waits up to
     * 30 s, closing system dialogs; if it never comes, says which window has it.
     */
    private fun waitForFocus() {
        val end = System.currentTimeMillis() + 30_000
        while (System.currentTimeMillis() < end) {
            var focused = false
            scenario.onActivity { focused = it.hasWindowFocus() }
            if (focused) return
            shell("am broadcast -a android.intent.action.CLOSE_SYSTEM_DIALOGS")
            shell("wm dismiss-keyguard")
            Thread.sleep(500)
        }
        val windows = shell("dumpsys window").lines().filter { "mCurrentFocus" in it || "mFocusedApp" in it }.joinToString(" | ") { it.trim() }
        fail("the app's window never got focus in 30 s; $windows")
    }

    /**
     * A real touch (`input tap`) on the element [expr] finds, at its place on
     * the screen: the page gets a real user gesture, which Espresso-Web's
     * synthetic clicks don't give (Chromium skips history entries made without
     * one, so Back left the app in run 48058647099).
     */
    private fun touch(what: String, expr: String) {
        waitForFocus()
        val r = js("(function(){const e=$expr; if(!e) return ''; e.scrollIntoView({block:'center'}); const b=e.getBoundingClientRect(); const h=document.elementFromPoint(b.left+b.width/2, b.top+b.height/2); const at=h ? (h.closest('[data-square]')?.dataset.square || h.tagName + '.' + h.className) : 'nothing'; return [b.left+b.width/2, b.top+b.height/2, devicePixelRatio, at].join(',')})()")
        val parts = r.trim('"').split(',')
        if (parts.size < 4) fail("nothing to touch: $what")
        val (x, y, dpr) = parts.take(3).map { it.toDouble() }
        val at = parts.drop(3).joinToString(",")
        val loc = IntArray(2)
        scenario.onActivity { it.webView.getLocationOnScreen(loc) }
        shell("input tap ${(loc[0] + x * dpr).toInt()} ${(loc[1] + y * dpr).toInt()}")
        log("touched $what (at ${x.toInt()},${y.toInt()} css px, ${at.take(40)} there)")
    }

    /**
     * Waits for the page to say it's ready (main[data-ready="true"]: React
     * runs it and what it loads first is in). Until then Next's HTML shows
     * with its controls disabled (runs 48058647099 and 48061989385: a tap did
     * nothing, a Play page stayed on "Loading Ply…").
     * If it never does, lists scripts that didn't load.
     */
    private fun waitHydrated(what: String) {
        val t0 = System.currentTimeMillis()
        try {
            // The page says it's ready: React runs it and what it loads first is in
            // (main[data-ready], the user's rule of 2026-12-08), not React's internals.
            waitUntil("$what ready", 60_000, "!!document.querySelector('main[data-ready=\"true\"]')")
            log("hydrated $what in ${System.currentTimeMillis() - t0} ms")
        } catch (e: AssertionError) {
            log("FAIL not hydrated: $what")
            log("FAIL scripts: ${js("[...document.scripts].filter(s => s.src).map(s => { const r = performance.getEntriesByName(s.src)[0]; return s.src.replace(location.origin, '') + ' ' + (r ? (r.responseStatus ?? '?') + ' ' + Math.round(r.duration) + 'ms' : 'no entry'); }).join(' | ')")}")
            log("FAIL readyState ${js("document.readyState")}")
            throw e
        }
    }

    private fun tapButton(text: String) {
        waitForFocus()
        onWebView().withElement(findElement(Locator.XPATH, "//button[contains(normalize-space(.), '$text')]")).perform(webClick())
    }

    // Parenthesised: it is used as `${status()}.startsWith(...) && ...`, and
    // without them that read `text || (''.startsWith(...) && ...)`, true as
    // soon as the status had any text (run 50451457378 "saw" Ply answer 1. e4
    // before the page had sent go, and touched d2 while Ply was thinking).
    private fun status() = "((document.querySelector('[role=status]')||{}).textContent||'')"
    /** Every piece on the board and its square, sorted: the position, as the page shows it. */
    private val boardJs = "[...document.querySelectorAll('[data-square] [data-piece]')].map(p => p.closest('[data-square]').dataset.square + p.dataset.piece).sort().join(' ')"
    /**
     * Your move [from]-[to] with real touches (Espresso-Web's synthetic
     * clicks never moved a piece: run 48069270326 sent no move at all, and
     * the old checks passed on the start position). Waits until the board
     * shows it; returns the position then.
     */
    private fun move(from: String, to: String): String {
        // One touch, no retry: a touch right after Ply's move must count (run
        // 48071879016 touched d2 before the page had the new legal moves, and
        // the board dropped it; the board now keeps such taps and replays them).
        touch(from, "document.querySelector('[data-square=$from]')")
        try {
            waitUntil("$from selected", 5_000, "document.querySelector('[data-square=$from]')?.getAttribute('aria-pressed') === 'true'")
        } catch (e: AssertionError) {
            log("FAIL $from not selected by one touch: ${js("document.querySelector('[data-square=$from]')?.getAttribute('aria-label')")}, status ${js(status())}")
            log("FAIL now: movable ${js("document.querySelectorAll('[data-square][class*=movable]').length")}; t=${js("Math.round(performance.now())")}; the page's last events ${js("(window.__ev||[]).slice(-12).join(' ')")}")
            throw e
        }
        touch(to, "document.querySelector('[data-square=$to]')")
        waitUntil("your move $from-$to on the board", 15_000, "!!document.querySelector('[data-square=$to] [data-piece^=w]') && !document.querySelector('[data-square=$from] [data-piece]')")
        return js(boardJs)
    }

    /**
     * Ply has answered your move [from]-[to]: it's your move again and the
     * board no longer marks both your squares as the last move (Ply's move
     * can't: its from-square can't be your to-square). Not "the board changed
     * since your move": run 50455517725's snapshot of your move came after
     * Ply's quick 1...e6, so the board never changed again.
     */
    private fun plyAnswered(from: String, to: String): String {
        val last = { sq: String -> "(document.querySelector('[data-square=$sq]')?.getAttribute('aria-label')||'').includes('last move')" }
        return "${status()}.startsWith('Your move') && !(${last(from)} && ${last(to)})"
    }

    @Test
    fun theApp() {
        scenario = ActivityScenario.launch(MainActivity::class.java)

        // 1. Home, from the APK, at the app's origin, with the bridge.
        waitUntil("Home loaded from the APK", 30_000, "document.body.innerText.includes('Start game')")
        waitHydrated("Home")
        assertEquals("\"https://appassets.androidplatform.net\"", js("location.origin"))
        assertEquals("true", js("typeof window.PlyNative === 'object'"))
        assertEquals("false", js("self.crossOriginIsolated"))

        // 2. No request leaves the WebView.
        js("window.__out = 'pending'; fetch('https://example.com/').then(r => window.__out = 'status ' + r.status, () => window.__out = 'refused')")
        waitUntil("a request to another origin finishes", 10_000, "window.__out !== 'pending'")
        assertNotEquals("\"status 200\"", js("window.__out"))
        log("ok another origin: ${js("window.__out")}")

        // 3. A game: the engine answers through the bridge.
        waitHydrated("Home, before Start game")
        js("window.__t0 = performance.now()")
        touch("Start game", "[...document.querySelectorAll('button')].find(b => b.textContent.includes('Start game'))")
        // Runs 48056300947 and 48058647099: after Espresso-Web's tap the page
        // stayed on Home, with no error. If Play doesn't come in 15 s: what the
        // page fetched after the tap, whether IndexedDB and Next's data request
        // for /play/ answer; then Play is opened directly so the rest still
        // runs, and the test fails at the end.
        var startFailed: String? = null
        try {
            waitUntil("Start game opens Play", 15_000, "location.pathname === '/play/'")
        } catch (e: AssertionError) {
            startFailed = e.message
            log("FAIL Start game: ${e.message}")
            log("FAIL fetched after the tap: ${js("performance.getEntriesByType('resource').filter(r => r.startTime > window.__t0).map(r => r.name.replace(location.origin, '') + ' ' + Math.round(r.duration) + 'ms').join(' | ')")}")
            js("window.__idb = 'pending'; const q = indexedDB.open('ply-probe'); q.onsuccess = () => window.__idb = 'ok'; q.onerror = () => window.__idb = 'error ' + q.error; q.onblocked = () => window.__idb = 'blocked'")
            js("window.__rsc = 'pending'; fetch('/play/index.txt', { headers: { RSC: '1' } }).then(r => window.__rsc = r.status + ' ' + r.headers.get('content-type'), e => window.__rsc = 'error ' + e)")
            Thread.sleep(3000)
            log("FAIL probes: indexedDB ${js("window.__idb")}, /play/index.txt ${js("window.__rsc")}")
            js("location.href = '/play/'")
            Thread.sleep(500)
        }
        waitHydrated("Play")
        waitUntil("Play: Your move.", 60_000, "location.pathname === '/play/' && ${status()}.startsWith('Your move')")
        // Every pointer and click event the page gets, with its square, for a
        // failure's log; installed once, so nothing delays the touches.
        js("(function(){window.__ev=[]; ['pointerdown','pointerup','pointercancel','click'].forEach(t=>document.addEventListener(t,e=>window.__ev.push(t+':'+(e.target.closest?.('[data-square]')?.dataset.square||e.target.tagName)+'@'+Math.round(performance.now())),{capture:true}))})()")
        move("e2", "e4")
        waitUntil("Ply answered 1. e4", 60_000, plyAnswered("e2", "e4"))

        // 4. The background during Ply's search: the search stops, and Ply
        //    searches again on return and moves.
        move("d2", "d4")
        scenario.moveToState(Lifecycle.State.CREATED)
        Thread.sleep(1500)
        scenario.moveToState(Lifecycle.State.RESUMED)
        waitUntil("Ply answered 2. d4 after the background", 60_000, plyAnswered("d2", "d4"))

        // The position after four plies, to find again after reopening (Ply's
        // second move may capture on d4 or e4, so no single square is checked).
        val position = js(boardJs)
        log("position ${position}")
        assertNotEquals("\"\"", position)

        // 5. Rotation keeps the activity and the page (no reload).
        var before: MainActivity? = null
        scenario.onActivity { before = it }
        js("window.__mark = 42")
        scenario.onActivity { it.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE }
        Thread.sleep(2000)
        scenario.onActivity { assertSame(before, it) }
        assertEquals("42", js("window.__mark"))
        scenario.onActivity { it.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_PORTRAIT }
        Thread.sleep(1000)
        log("ok rotation: same activity, same page")

        // 6. Back goes back in the app (Play -> Home).
        pressBack()
        waitUntil("Back from Play to Home", 10_000, "location.pathname === '/' && document.body.innerText.includes('Start game')")

        // 7. The game in progress was kept: Play opened afresh resumes it.
        js("location.href = '/play/'")
        Thread.sleep(500)
        waitHydrated("Play, opened afresh")
        waitUntil("the game resumed from storage", 30_000, "$boardJs === $position && ${status()}.startsWith('Your move')")

        // 8. The activity recreated (as after process death): the same page, the same game.
        scenario.recreate()
        waitUntil("after recreate: Play, the same game", 30_000, "location.pathname === '/play/' && $boardJs === $position && ${status()}.startsWith('Your move')")

        // 9. bench through the WebView, the bridge and the native engine.
        js("location.href = '/bench/'")
        waitUntil("/bench/ ready", 30_000, "[...document.querySelectorAll('button')].some(b => b.textContent.includes('Run bench') && !b.disabled)")
        tapButton("Run bench")
        waitUntil("bench 246993 every run (nnue)", 300_000, "(document.querySelector('[data-testid=bench-result]')||{}).textContent?.includes('nodes 246993 every run (nnue)')")
        log("PLYAPPBENCH ${js("document.querySelector('[data-testid=bench-result]').textContent")}")

        startFailed?.let { fail("Start game didn't open Play: $it") }
        log("APP OK")
        scenario.close()
    }
}
