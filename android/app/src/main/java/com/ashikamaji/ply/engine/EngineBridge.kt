package com.ashikamaji.ply.engine

import java.util.concurrent.LinkedBlockingQueue

/**
 * Runs an [Engine] off the caller's thread, as the web app's Web Worker runs
 * ply.wasm off the page's (DESIGN.md, "The Android app").
 *
 * - [send] never blocks: commands queue for one engine thread, which runs
 *   them in order. "go" returns at once and the search runs on the engine's
 *   own thread, so legalmoves, san and fromsan are answered during a search.
 * - Output lines go to [deliver] in the order the engine wrote them, from
 *   one reader thread (the app posts them on to the page from there).
 *
 * The engine thread has an 8 MB stack: bench runs on it (the search thread
 * is the engine's own std::thread, with Android's default stack; DESIGN.md).
 */
class EngineBridge(private val engine: Engine, private val deliver: (String) -> Unit) {
    private val commands = LinkedBlockingQueue<Any>()
    private val stopMarker = Any()
    private var engineThread: Thread? = null
    private var readerThread: Thread? = null

    /** Starts the engine and both threads; [onError] if the engine can't start. */
    @Synchronized
    fun start(onError: (Throwable) -> Unit = {}) {
        if (engineThread != null) return
        readerThread = Thread({
            while (true) {
                val line = engine.nextLine() ?: break
                deliver(line)
            }
        }, "ply-engine-output").apply {
            isDaemon = true
            start()
        }
        engineThread = Thread(null, {
            try {
                engine.start()
            } catch (e: Throwable) {
                onError(e)
                engine.close()
                return@Thread
            }
            while (true) {
                val next = commands.take()
                if (next === stopMarker) break
                engine.command(next as String)
            }
            engine.close()
        }, "ply-engine", 8L shl 20).apply {
            isDaemon = true
            start()
        }
    }

    /** Queues one UCI command line; returns at once. */
    fun send(line: String) {
        commands.put(line)
    }

    /** Stops any search ("quit"), ends both threads once the queue before it has run. */
    fun close() {
        commands.put("quit")
        commands.put(stopMarker)
    }

    /** Waits for both threads to end (tests). */
    fun join(timeoutMs: Long) {
        engineThread?.join(timeoutMs)
        readerThread?.join(timeoutMs)
    }
}
