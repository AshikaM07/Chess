package com.ashikamaji.ply.app

import android.app.Application
import android.os.Handler
import android.os.Looper
import android.util.Log
import com.ashikamaji.ply.BuildConfig
import com.ashikamaji.ply.engine.EngineBridge
import com.ashikamaji.ply.engine.NativeEngine

/**
 * The engine lives as long as the process (DESIGN.md, "The app itself"): one
 * [EngineBridge] for every page and every activity, so rotation and moving
 * between pages never restart it. Its lines go to whichever page is
 * listening ([sink], set by the activity, used on the main thread only).
 */
class PlyApp : Application() {
    private val main = Handler(Looper.getMainLooper())

    /** Sends one message to the page that is listening; null when none is. Main thread only. */
    var sink: ((String) -> Unit)? = null

    /** Why the engine couldn't start, once it has failed; read on the main thread. */
    var engineError: String? = null
        private set

    val engine: EngineBridge by lazy {
        EngineBridge(NativeEngine) { line ->
            // Debug builds: when the engine answers, before the main thread passes it on.
            if (BuildConfig.DEBUG && (line == "uciok" || line == "readyok" || line.startsWith("legal"))) Log.i("PlyPage", "engine said ${line.take(40)}")
            main.post { sink?.invoke("uci $line") }
        }.also { bridge ->
            bridge.start { e ->
                main.post {
                    engineError = e.message ?: e.toString()
                    sink?.invoke("engine-error $engineError")
                }
            }
        }
    }

    /** Starts the engine now rather than at the page's first command (once per process). */
    fun startEngine() {
        engine
    }
}
