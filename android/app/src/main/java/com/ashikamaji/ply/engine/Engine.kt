package com.ashikamaji.ply.engine

/**
 * A UCI engine driven one command line at a time, whose output is read line
 * by line: the same contract as the web app's ply-worker.js (DESIGN.md,
 * "The Android app"). [NativeEngine] in the app; a fake in the unit tests.
 */
interface Engine {
    /** Once, before any command, on the thread that will run the commands. */
    fun start()

    /** One UCI command line; false after "quit". "go" returns at once (the search has its own thread). */
    fun command(line: String): Boolean

    /** The next output line, waiting for one; null once [close]d and empty. */
    fun nextLine(): String?

    /** Wakes [nextLine] for good. */
    fun close()
}
