package com.ashikamaji.ply.engine

import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import org.junit.runner.RunWith
import java.util.Collections

/**
 * The native engine through the bridge, on a device (DESIGN.md, "The Android
 * app"): bench must be exactly 246993 nodes (the default, nnue) and 289924 with
 * classic, as natively and in WASM, and
 * tools/wasm/protocol.mjs's checks hold here too. One test: the engine is
 * one per process (libply.so's state), as in the app.
 */
@RunWith(AndroidJUnit4::class)
class NativeEngineProtocolTest {
    private val lines: MutableList<String> = Collections.synchronizedList(mutableListOf())
    private val bridge = EngineBridge(NativeEngine) { lines += it }

    private fun count(re: Regex) = synchronized(lines) { lines.count { re.containsMatchIn(it) } }

    private fun snapshot(): List<String> = synchronized(lines) { lines.toList() }

    /**
     * Runs [send], then waits until [n] more lines matching [re] have arrived
     * than before it ran; returns the last. Counted before sending, as
     * protocol.mjs does: a reply can arrive before a wait begins (it did, run
     * 47877362073: a stop answered within the millisecond).
     */
    private fun expect(re: Regex, n: Int, ms: Long, what: String, send: () -> Unit): String {
        val start = count(re)
        send()
        val t0 = System.currentTimeMillis()
        while (System.currentTimeMillis() - t0 < ms) {
            if (count(re) - start >= n) return snapshot().last { re.containsMatchIn(it) }
            Thread.sleep(5)
        }
        fail("timeout after $ms ms waiting for $what; last lines: ${snapshot().takeLast(8)}")
        error("unreachable")
    }

    private fun step(name: String, body: () -> Unit) {
        val t0 = System.currentTimeMillis()
        body()
        Log.i(TAG, "ok  $name (${System.currentTimeMillis() - t0} ms)")
    }

    @Test
    fun benchAndProtocol() {
        assertEquals(null, NativeEngine.loadError)
        bridge.start { fail("engine didn't start: $it") }
        val bestmove = Regex("^bestmove ")

        step("uci -> uciok; Hash 32 by default, at most 256") {
            expect(Regex("^uciok$"), 1, 10_000, "uciok") { bridge.send("uci") }
            val hash = snapshot().first { it.startsWith("option name Hash") }
            assertTrue(hash, hash.endsWith("default 32 min 1 max 256"))
        }

        // The embedded net is the default (DESIGN.md, "NNUE in the search"):
        // bench is 246993, as natively and in WASM; classic stays 289924.
        step("bench (default Eval nnue): exactly 246993 nodes") {
            assertTrue(snapshot().any { it == "option name Eval type combo default nnue var classic var nnue" })
            val t0 = System.nanoTime()
            val line = expect(Regex("^Nodes searched"), 1, 300_000, "bench") { bridge.send("bench") }
            val ms = (System.nanoTime() - t0) / 1e6
            val nodes = line.substringAfter(":").trim().toLong()
            Log.i(TAG, "PLYBENCH nnue nodes $nodes ms ${ms.toLong()} nps ${(nodes / (ms / 1000)).toLong()} abi ${android.os.Build.SUPPORTED_ABIS.first()}")
            assertEquals(246993L, nodes)
        }

        step("bench with Eval classic: exactly 289924 nodes") {
            val t0 = System.nanoTime()
            val line = expect(Regex("^Nodes searched"), 1, 300_000, "classic bench") {
                bridge.send("setoption name Eval value classic")
                bridge.send("bench")
            }
            val ms = (System.nanoTime() - t0) / 1e6
            val nodes = line.substringAfter(":").trim().toLong()
            Log.i(TAG, "PLYBENCH classic nodes $nodes ms ${ms.toLong()} nps ${(nodes / (ms / 1000)).toLong()} abi ${android.os.Build.SUPPORTED_ABIS.first()}")
            assertEquals(289924L, nodes)
            bridge.send("setoption name Eval value nnue")
        }

        step("position + go depth 8 -> legal bestmove") {
            val bm = expect(bestmove, 1, 30_000, "bestmove") {
                bridge.send("ucinewgame")
                bridge.send("position startpos moves e2e4 e7e5 g1f3")
                bridge.send("go depth 8")
            }
            assertTrue(bm, Regex("^bestmove [a-h][1-8][a-h][1-8][qrbn]?$").matches(bm))
        }

        step("promotion: bestmove a7a8q") {
            val bm = expect(bestmove, 1, 10_000, "bestmove") {
                bridge.send("position fen 4k3/P7/8/8/8/8/8/4K3 w - - 0 1")
                bridge.send("go depth 6")
            }
            assertEquals("bestmove a7a8q", bm)
        }

        step("go infinite -> stop, 50 times") {
            for (i in 0 until 50) {
                expect(bestmove, 1, 3_000, "bestmove after stop (cycle ${i + 1})") {
                    bridge.send("position startpos")
                    bridge.send("go infinite")
                    Thread.sleep(20L + (i % 5) * 40L) // stop at different points in the search
                    bridge.send("stop")
                }
            }
        }

        step("legalmoves, san and fromsan during a search, before the bestmove") {
            expect(bestmove, 1, 5_000, "bestmove") {
                bridge.send("position startpos moves e2e4 e7e5")
                val bestBefore = count(bestmove)
                bridge.send("go infinite")
                Thread.sleep(100)
                val lm = expect(Regex("^legalmoves "), 1, 1_000, "legalmoves") { bridge.send("legalmoves") }
                val want = "legalmoves status ongoing check no fen rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2 moves "
                assertTrue(lm, lm.startsWith(want) && lm.removePrefix(want).split(" ").size == 29)
                val san = expect(Regex("^san( |$)"), 1, 1_000, "san") { bridge.send("san g1f3 b8c6 f1b5 a7a6 b5c6 d7c6 e1g1") }
                assertEquals("san Nf3 Nc6 Bb5 a6 Bxc6 dxc6 O-O", san)
                expect(Regex("^fromsan"), 1, 1_000, "fromsan") { bridge.send("fromsan Nf3 Nc6") }
                assertEquals("the search finished before the replies", bestBefore, count(bestmove))
                bridge.send("stop")
            }
        }

        step("no interleaved lines: san and legalmoves fired into 10 searches") {
            bridge.send("position startpos moves e2e4 e7e5")
            val first = snapshot().size
            for (round in 0 until 10) {
                expect(bestmove, 1, 10_000, "bestmove (round ${round + 1})") {
                    bridge.send("go movetime 150")
                    for (i in 0 until 30) {
                        bridge.send(if (i % 2 == 1) "legalmoves" else "san g1f3 b8c6 f1b5")
                        Thread.sleep(3)
                    }
                }
            }
            Thread.sleep(300)
            val got = snapshot().drop(first)
            val legal = "legalmoves status ongoing check no fen rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2 moves "
            val info = Regex("^info (depth \\d+ score (cp|mate) -?\\d+ nodes \\d+ time \\d+ hashfull \\d+ pv( [a-h][1-8][a-h][1-8][qrbn]?)+|string tt probes \\d+( \\w+ \\d+)+|string stack( \\w+ \\d+)+( reached-unpainted| at-most)*)$")
            val bad = got.filterNot { it == "san Nf3 Nc6 Bb5" || it.startsWith(legal) || Regex("^bestmove [a-h][1-8][a-h][1-8][qrbn]?$").matches(it) || info.matches(it) }
            assertTrue("malformed lines: ${bad.take(5)}", bad.isEmpty())
            assertEquals(150, got.count { it == "san Nf3 Nc6 Bb5" })
            assertEquals(150, got.count { it.startsWith(legal) })
            assertEquals(10, got.count { it.startsWith("bestmove ") })
        }

        step("isready during a search -> readyok") {
            expect(bestmove, 1, 3_000, "bestmove") {
                bridge.send("go infinite")
                Thread.sleep(50)
                expect(Regex("^readyok$"), 1, 1_000, "readyok") { bridge.send("isready") }
                bridge.send("stop")
            }
        }

        step("memory stress: 60 cycles of Hash changes (up to 256), ucinewgame, searches, bench during a search") {
            val sizes = listOf(32, 1, 256, 16, 128, 2, 32, 4)
            for (i in 0 until 60) {
                bridge.send("setoption name Hash value ${sizes[i % sizes.size]}")
                bridge.send("ucinewgame")
                bridge.send("position startpos moves e2e4 c7c5")
                if (i % 10 == 9) {
                    val line = expect(Regex("^Nodes searched"), 1, 300_000, "bench (cycle ${i + 1})") {
                        bridge.send("go infinite")
                        Thread.sleep(20)
                        bridge.send("bench") // must stop the search first
                    }
                    assertEquals("bench during a search", 246993L, line.substringAfter(":").trim().toLong())
                    continue
                }
                // Two searches, two bestmoves: the second "go" stops the first.
                // Over 5 s is logged as SLOW (run 48008571423 saw no output for
                // 5 s at cycle 21, after the WebView test): only 60 s fails, with
                // an isready to tell a stuck engine from a slow one.
                val t0 = System.currentTimeMillis()
                val before = count(bestmove)
                try {
                    expect(bestmove, 2, 60_000, "2 bestmoves (cycle ${i + 1})") {
                        bridge.send("go infinite")
                        Thread.sleep(10L + (i % 4) * 25L)
                        bridge.send("position startpos") // a burst while the search runs
                        bridge.send("go infinite")
                        bridge.send("stop")
                    }
                } catch (e: AssertionError) {
                    val alive = runCatching { expect(Regex("^readyok$"), 1, 10_000, "readyok") { bridge.send("isready") } }.isSuccess
                    fail("cycle ${i + 1}: ${count(bestmove) - before} of 2 bestmoves in 60 s; isready answered: $alive; ${e.message}")
                }
                val ms = System.currentTimeMillis() - t0
                if (ms > 5_000) Log.i(TAG, "SLOW cycle ${i + 1}: 2 bestmoves took $ms ms (Hash ${sizes[i % sizes.size]} MB)")
            }
            expect(Regex("^readyok$"), 1, 5_000, "readyok after the stress") { bridge.send("isready") }
        }

        // The search thread's stack (DESIGN.md, "The search thread's stack"):
        // the debug APK's engine reports how much of it each search used.
        // Long searches on sharp positions: checks, captures, deep endgames.
        step("stack: long searches on sharp positions, headroom at least the stack used") {
            val positions = listOf(
                "kiwipete" to "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
                "wac001" to "2rr3k/pp3pp1/1nnqbN1p/3pN3/2pP4/2P3Q1/PPB4P/R4RK1 w - - 0 1",
                "queens-open-kings" to "k7/8/8/3q4/8/8/3Q4/7K w - - 0 1",
                "rook-endgame-checks" to "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
                "fine70" to "8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1",
            )
            val probe = Regex("^info string stack size (\\d+) guard (\\d+) used (\\d+) headroom (\\d+) think (\\d+) maxply (\\d+)( reached-unpainted)?( at-most)?$")
            for ((name, fen) in positions) {
                expect(bestmove, 1, 10_000, "bestmove ($name)") {
                    bridge.send("ucinewgame")
                    bridge.send("position fen $fen")
                    bridge.send("go infinite")
                    Thread.sleep(SEARCH_MS)
                    bridge.send("stop")
                }
                val line = snapshot().last { probe.matches(it) }
                val (size, guard, used, headroom, think, maxPly) = probe.matchEntire(line)!!.destructured
                val bound = if (line.endsWith("at-most")) " (at most)" else ""
                Log.i(TAG, "PLYSTACK $name size $size guard $guard used $used$bound headroom $headroom think $think maxply $maxPly abi ${android.os.Build.SUPPORTED_ABIS.first()}")
                assertFalse("the search went below the painted stack: $line", line.endsWith("reached-unpainted"))
                assertTrue("headroom under the stack used (less than 2x): $line", headroom.toLong() >= used.toLong())
            }
        }

        step("quit during a search: both threads end") {
            bridge.send("go infinite")
            Thread.sleep(100)
            bridge.close()
            bridge.join(5_000)
            assertFalse(snapshot().any { it.startsWith("info string stderr") && it.contains("abort", ignoreCase = true) })
        }
        Log.i(TAG, "PROTOCOL OK")
    }

    companion object {
        const val TAG = "PlyEngineTest"
        const val SEARCH_MS = 40_000L
    }
}
