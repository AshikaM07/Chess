package com.ashikamaji.ply.app

import android.annotation.SuppressLint
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.content.res.Configuration
import android.graphics.Color
import android.net.Uri
import android.os.Bundle
import android.os.SystemClock
import android.util.Log
import android.view.ViewGroup
import android.webkit.ValueCallback
import android.webkit.WebChromeClient
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.FrameLayout
import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.activity.SystemBarStyle
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContract
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.splashscreen.SplashScreen.Companion.installSplashScreen
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.webkit.JavaScriptReplyProxy
import androidx.webkit.WebViewAssetLoader
import androidx.webkit.WebViewCompat
import androidx.webkit.WebViewFeature
import com.ashikamaji.ply.BuildConfig
import java.io.ByteArrayInputStream
import java.io.IOException
import java.util.concurrent.ConcurrentHashMap

/** The page's messages that debug builds log (the replies it waits for). */
private val KEY_REPLY = Regex("^(uci (uciok|readyok|legalmoves|bestmove)|engine-error|pause|resume|saved|update)")

/**
 * Ply for Android: the web UI (web/out-android, in the APK's assets) in one
 * WebView, the engine native behind the PlyNative bridge (DESIGN.md, "The
 * Android app" and "The app itself").
 */
class MainActivity : ComponentActivity() {
    companion object {
        const val HOST = "appassets.androidplatform.net"
        const val ORIGIN = "https://$HOST"
        private const val TAG = "Ply"
        private const val BG_DARK = 0xFF0D1110.toInt()
        private const val BG_LIGHT = 0xFFF4F3EE.toInt()
    }

    private val app get() = application as PlyApp
    private lateinit var root: FrameLayout
    lateinit var webView: WebView
        private set

    /** The listening page's way back (each page load brings a new one). */
    private var page: JavaScriptReplyProxy? = null
    private var pageReady = false
    private var stopped = false
    private var dark: Boolean? = null
    private lateinit var updates: UpdateChecker
    private val sink: (String) -> Unit = { msg ->
        // Debug builds: the replies the page waits for, when they reach it
        // (the first "uci" waited 3-5 s for uciok on the emulator; this says where).
        if (BuildConfig.DEBUG && KEY_REPLY.containsMatchIn(msg)) Log.i("PlyPage", "to page ${msg.take(60)}${if (page == null) " (no page)" else ""}")
        page?.postMessage(msg)
    }

    // Save as (the Storage Access Framework): one at a time.
    private var pendingSave: PageMessage.Save? = null
    private val saveAs = registerForActivityResult(CreateDocument()) { uri -> finishSave(uri) }

    // <input type="file"> (Analysis's PGN import).
    private var fileCallback: ValueCallback<Array<Uri>>? = null
    private val openFile = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { r ->
        fileCallback?.onReceiveValue(WebChromeClient.FileChooserParams.parseResult(r.resultCode, r.data))
        fileCallback = null
    }

    @SuppressLint("SetJavaScriptEnabled")
    override fun onCreate(savedInstanceState: Bundle?) {
        val splash = installSplashScreen()
        super.onCreate(savedInstanceState)
        // The splash stays until the page is listening, at most 2 s.
        val splashUntil = SystemClock.uptimeMillis() + 2000
        splash.setKeepOnScreenCondition { !pageReady && SystemClock.uptimeMillis() < splashUntil }

        updates = UpdateChecker(this, BuildConfig.VERSION_CODE, release = !BuildConfig.DEBUG)
        if (BuildConfig.DEBUG && savedInstanceState != null) Log.i("PlyPage", "recreated; configuration ${resources.configuration}")
        WebView.setWebContentsDebuggingEnabled(BuildConfig.DEBUG)

        root = FrameLayout(this)
        webView = WebView(this)
        root.addView(webView, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
        setContentView(root)
        applyTheme(systemDark())
        // Edge to edge: the page sits inside the system bars and the keyboard.
        ViewCompat.setOnApplyWindowInsetsListener(root) { v, insets ->
            val bars = insets.getInsets(WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout())
            val ime = insets.getInsets(WindowInsetsCompat.Type.ime())
            v.setPadding(bars.left, bars.top, bars.right, maxOf(bars.bottom, ime.bottom))
            WindowInsetsCompat.CONSUMED
        }

        webView.settings.apply {
            javaScriptEnabled = true
            domStorageEnabled = true  // the page's preferences (localStorage)
            allowFileAccess = false
            allowContentAccess = false
            setSupportMultipleWindows(false)  // target=_blank stays here, so the link rule below sees it
        }
        webView.setBackgroundColor(if (dark == true) BG_DARK else BG_LIGHT)
        val loader = WebViewAssetLoader.Builder().setDomain(HOST).addPathHandler("/", WebContent(this)).build()
        webView.webViewClient = object : WebViewClient() {
            override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest): WebResourceResponse {
                val url = request.url
                // The app's own content, and nothing else: no request leaves the WebView.
                if (url.scheme == "https" && url.host == HOST) {
                    return loader.shouldInterceptRequest(url) ?: empty(404, "Not Found")
                }
                return empty(403, "Forbidden")
            }

            override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest): Boolean {
                val url = request.url
                if (url.scheme == "https" && url.host == HOST) return false
                openOutside(url)
                return true
            }

            // Debug builds: every navigation (pushState too) in Logcat, tag PlyPage.
            override fun doUpdateVisitedHistory(view: WebView, url: String, isReload: Boolean) {
                if (BuildConfig.DEBUG) Log.i("PlyPage", "at $url${if (isReload) " (reload)" else ""}")
            }

            override fun onPageStarted(view: WebView, url: String, favicon: android.graphics.Bitmap?) {
                if (BuildConfig.DEBUG) Log.i("PlyPage", "load $url")
            }

            // The page's renderer died (out of memory, or a crash): start
            // again rather than let the whole app crash; the page comes
            // back at the same address with the game from IndexedDB.
            override fun onRenderProcessGone(view: WebView, detail: android.webkit.RenderProcessGoneDetail): Boolean {
                Log.e(TAG, "the page's renderer is gone (crashed: ${detail.didCrash()})")
                recreate()
                return true
            }
        }
        webView.webChromeClient = object : WebChromeClient() {
            override fun onConsoleMessage(message: android.webkit.ConsoleMessage): Boolean {
                if (BuildConfig.DEBUG && message.messageLevel() != android.webkit.ConsoleMessage.MessageLevel.LOG) {
                    Log.i("PlyPage", "console ${message.messageLevel()}: ${message.message().take(300)} (${message.sourceId().substringAfterLast('/')}:${message.lineNumber()})")
                }
                return false
            }

            override fun onShowFileChooser(view: WebView, callback: ValueCallback<Array<Uri>>, params: FileChooserParams): Boolean {
                fileCallback?.onReceiveValue(null)
                fileCallback = callback
                // Any file: .pgn files often have no MIME type Android knows; the page checks the text.
                val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                try {
                    openFile.launch(intent)
                } catch (e: ActivityNotFoundException) {
                    fileCallback = null
                    callback.onReceiveValue(null)
                }
                return true
            }
        }

        if (WebViewFeature.isFeatureSupported(WebViewFeature.WEB_MESSAGE_LISTENER)) {
            // The bridge, for the app's own origin only (DESIGN.md: no global @JavascriptInterface).
            WebViewCompat.addWebMessageListener(webView, "PlyNative", setOf(ORIGIN)) { _, message, origin, isMainFrame, reply ->
                if (isMainFrame && origin.toString() == ORIGIN) onPage(message.data ?: "", reply)
            }
        } else {
            // The page then says the engine bridge is missing (its engine error screen).
            Log.e(TAG, "this WebView has no WebMessageListener")
        }
        app.sink = sink
        app.startEngine()

        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                val path = Uri.parse(webView.url ?: "").path
                if (path.isNullOrEmpty() || path == "/" || !webView.canGoBack()) {
                    isEnabled = false
                    onBackPressedDispatcher.onBackPressed()  // leaves the app
                    isEnabled = true
                } else {
                    webView.goBack()
                }
            }
        })

        // After process death the page comes back at the same address; the
        // game itself comes back from IndexedDB, as on the web.
        val start = savedInstanceState?.getString("url")?.takeIf { it.startsWith("$ORIGIN/") } ?: ownPage(intent) ?: "$ORIGIN/"
        webView.loadUrl(start)
    }

    /**
     * A page of the app's own, from the launching intent's data (adb's
     * `am start -d https://appassets.androidplatform.net/bench/`: the hidden
     * /bench/ page has no link). Anything at another origin is ignored.
     */
    private fun ownPage(intent: Intent?): String? = intent?.dataString?.takeIf { it.startsWith("$ORIGIN/") }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        ownPage(intent)?.let { webView.loadUrl(it) }
    }

    private fun onPage(text: String, reply: JavaScriptReplyProxy) {
        if (BuildConfig.DEBUG) Log.i("PlyPage", "message ${text.take(60)}")
        page = reply
        when (val m = PageMessage.parse(text)) {
            is PageMessage.Uci -> app.engine.send(m.line)
            is PageMessage.Hello -> {
                pageReady = true
                app.engineError?.let { reply.postMessage("engine-error $it") }
                updates.known()?.let { reply.postMessage("update $it") }
                if (stopped) reply.postMessage("pause")
            }
            is PageMessage.Theme -> applyTheme(m.dark)
            is PageMessage.Save -> startSave(m)
            is PageMessage.Unknown -> Log.w(TAG, "unknown message from the page: ${m.text.take(40)}")
        }
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        // The page's text follows Android's font size, as at start.
        webView.settings.textZoom = (newConfig.fontScale * 100).toInt()
    }

    override fun onStart() {
        super.onStart()
        if (stopped) {
            stopped = false
            page?.postMessage("resume")
        }
        updates.checkIfDue { name -> runOnUiThread { page?.postMessage("update $name") } }
    }

    override fun onStop() {
        // In the background the search stops (DESIGN.md): the page hears
        // "pause" first, so it knows the bestmove that follows was cut short.
        if (!isChangingConfigurations) {
            stopped = true
            page?.postMessage("pause")
            app.engine.send("stop")
        }
        super.onStop()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        webView.url?.takeIf { it.startsWith("$ORIGIN/") }?.let { outState.putString("url", it) }
    }

    override fun onDestroy() {
        // The engine stays (the Application's); only this page stops listening.
        if (app.sink === sink) app.sink = null
        page = null
        fileCallback?.onReceiveValue(null)
        fileCallback = null
        webView.destroy()
        super.onDestroy()
    }

    private fun systemDark(): Boolean =
        (resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES

    /** The system bars follow the page's theme (it reports "theme light|dark"). */
    private fun applyTheme(isDark: Boolean) {
        if (dark == isDark) return
        dark = isDark
        val bg = if (isDark) BG_DARK else BG_LIGHT
        root.setBackgroundColor(bg)
        window.setBackgroundDrawable(android.graphics.drawable.ColorDrawable(bg))
        val style = if (isDark) SystemBarStyle.dark(Color.TRANSPARENT) else SystemBarStyle.light(Color.TRANSPARENT, Color.TRANSPARENT)
        enableEdgeToEdge(statusBarStyle = style, navigationBarStyle = style)
    }

    private fun openOutside(url: Uri) {
        if (url.scheme !in setOf("https", "http", "mailto")) return
        try {
            startActivity(Intent(Intent.ACTION_VIEW, url).addCategory(Intent.CATEGORY_BROWSABLE))
        } catch (e: ActivityNotFoundException) {
            Log.w(TAG, "nothing opens $url")
        }
    }

    private fun startSave(save: PageMessage.Save) {
        if (pendingSave != null) {
            page?.postMessage("saved ${save.id} failed")
            return
        }
        pendingSave = save
        try {
            saveAs.launch(save)
        } catch (e: ActivityNotFoundException) {
            pendingSave = null
            page?.postMessage("saved ${save.id} failed")
        }
    }

    private fun finishSave(uri: Uri?) {
        val save = pendingSave ?: return
        pendingSave = null
        val result = if (uri == null) {
            "cancelled"
        } else {
            try {
                contentResolver.openOutputStream(uri, "wt")?.use { it.write(save.text.toByteArray(Charsets.UTF_8)) } ?: throw IOException("no stream")
                "ok"
            } catch (e: Exception) {
                Log.w(TAG, "Save as failed", e)
                "failed"
            }
        }
        page?.postMessage("saved ${save.id} $result")
    }

    private class CreateDocument : ActivityResultContract<PageMessage.Save, Uri?>() {
        override fun createIntent(context: Context, input: PageMessage.Save): Intent =
            Intent(Intent.ACTION_CREATE_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType(input.type)
                .putExtra(Intent.EXTRA_TITLE, input.name)

        override fun parseResult(resultCode: Int, intent: Intent?): Uri? = intent?.data.takeIf { resultCode == android.app.Activity.RESULT_OK }
    }

    /** web/out-android, from the APK's assets/web/ (AssetPaths has the rules). */
    private class WebContent(context: Context) : WebViewAssetLoader.PathHandler {
        private val assets = context.applicationContext.assets
        private val known = ConcurrentHashMap<String, Boolean>()

        private fun exists(file: String): Boolean = known.getOrPut(file) {
            try {
                assets.open("web/$file").close()
                true
            } catch (e: IOException) {
                false
            }
        }

        override fun handle(path: String): WebResourceResponse {
            val hit = AssetPaths.resolve(path, ::exists)
            val stream = try {
                assets.open("web/${hit.file}")
            } catch (e: IOException) {
                return empty(404, "Not Found")
            }
            val reason = if (hit.status == 200) "OK" else "Not Found"
            return WebResourceResponse(hit.mime, if (AssetPaths.isText(hit.mime)) "utf-8" else null, hit.status, reason, mapOf("Cache-Control" to "no-cache"), stream)
        }
    }
}

private fun empty(status: Int, reason: String) =
    WebResourceResponse("text/plain", "utf-8", status, reason, emptyMap(), ByteArrayInputStream(ByteArray(0)))
