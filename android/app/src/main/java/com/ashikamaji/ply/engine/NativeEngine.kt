package com.ashikamaji.ply.engine

/**
 * The Ply engine in libply.so (engine/src/android_main.cpp: the same
 * UCI::handle() as the native and WASM builds).
 */
object NativeEngine : Engine {
    /** Why libply.so didn't load (the app then shows the engine error screen), or null. */
    val loadError: Throwable? = try {
        System.loadLibrary("ply")
        null
    } catch (e: Throwable) {
        e
    }

    override fun start() {
        loadError?.let { throw IllegalStateException("libply.so didn't load", it) }
        nativeInit()
    }

    override fun command(line: String): Boolean = nativeCommand(line)

    override fun nextLine(): String? = nativeNextLine()

    override fun close() = nativeClose()

    @JvmStatic private external fun nativeInit()

    @JvmStatic private external fun nativeCommand(line: String): Boolean

    @JvmStatic private external fun nativeNextLine(): String?

    @JvmStatic private external fun nativeClose()
}
