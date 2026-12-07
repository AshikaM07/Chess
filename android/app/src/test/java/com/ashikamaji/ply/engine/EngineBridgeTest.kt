package com.ashikamaji.ply.engine

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Collections
import java.util.concurrent.CountDownLatch
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit

/** The bridge's contract (DESIGN.md, "The Android app"), with a fake engine. */
class EngineBridgeTest {
    /** "echo X" writes X; "block" waits for [release]; "quit" returns false. */
    private class FakeEngine(private val failStart: Boolean = false) : Engine {
        val ran: MutableList<String> = Collections.synchronizedList(mutableListOf())
        val threads: MutableSet<String> = Collections.synchronizedSet(mutableSetOf())
        val release = CountDownLatch(1)
        private val out = LinkedBlockingQueue<Any>()
        private val closed = Any()

        override fun start() {
            if (failStart) throw IllegalStateException("no library")
        }

        override fun command(line: String): Boolean {
            threads += Thread.currentThread().name
            ran += line
            when {
                line == "block" -> release.await(5, TimeUnit.SECONDS)
                line.startsWith("echo ") -> out.put(line.removePrefix("echo "))
            }
            return line != "quit"
        }

        override fun nextLine(): String? {
            val next = out.take()
            return if (next === closed) null else next as String
        }

        override fun close() {
            out.put(closed)
        }
    }

    private fun collector(): Pair<LinkedBlockingQueue<Pair<String, String>>, (String) -> Unit> {
        val got = LinkedBlockingQueue<Pair<String, String>>()
        return got to { line: String -> got.put(line to Thread.currentThread().name) }
    }

    @Test
    fun sendNeverBlocksWhileACommandRuns() {
        val engine = FakeEngine()
        val (got, deliver) = collector()
        val bridge = EngineBridge(engine, deliver)
        bridge.start()
        bridge.send("block")
        val t0 = System.nanoTime()
        repeat(100) { bridge.send("echo $it") }
        val ms = (System.nanoTime() - t0) / 1_000_000
        assertTrue("100 sends took $ms ms while a command was blocked", ms < 200)
        assertEquals(null, got.poll(100, TimeUnit.MILLISECONDS)) // still blocked: nothing ran yet
        engine.release.countDown()
        repeat(100) { assertEquals("$it", got.poll(2, TimeUnit.SECONDS)!!.first) }
        bridge.close()
        bridge.join(2000)
    }

    @Test
    fun commandsRunInOrderOnTheEngineThreadAndLinesArriveInOrderOnTheReader() {
        val engine = FakeEngine()
        val (got, deliver) = collector()
        val bridge = EngineBridge(engine, deliver)
        bridge.start()
        val caller = Thread.currentThread().name
        val lines = (1..500).map { "echo line $it" }
        lines.forEach(bridge::send)
        val received = (1..500).map { got.poll(2, TimeUnit.SECONDS)!! }
        assertEquals(lines.map { it.removePrefix("echo ") }, received.map { it.first })
        assertEquals(setOf("ply-engine-output"), received.map { it.second }.toSet())
        assertEquals(lines, engine.ran.toList())
        assertEquals(setOf("ply-engine"), engine.threads.toSet())
        assertTrue(caller !in engine.threads)
        bridge.close()
        bridge.join(2000)
    }

    @Test
    fun closeRunsWhatWasQueuedThenQuitsAndEndsBothThreads() {
        val engine = FakeEngine()
        val (got, deliver) = collector()
        val bridge = EngineBridge(engine, deliver)
        bridge.start()
        bridge.send("echo last")
        bridge.close()
        bridge.join(2000)
        assertEquals("last", got.poll(1, TimeUnit.SECONDS)!!.first)
        assertEquals(listOf("echo last", "quit"), engine.ran.toList())
    }

    @Test
    fun anEngineThatCantStartReportsAndDoesNotHang() {
        val engine = FakeEngine(failStart = true)
        val errors = LinkedBlockingQueue<Throwable>()
        val bridge = EngineBridge(engine) {}
        bridge.start { errors.put(it) }
        assertEquals("no library", errors.poll(2, TimeUnit.SECONDS)!!.message)
        bridge.send("echo never")
        bridge.join(2000)
        assertTrue(engine.ran.isEmpty())
    }
}
