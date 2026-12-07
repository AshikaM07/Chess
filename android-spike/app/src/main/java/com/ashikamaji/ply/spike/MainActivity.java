package com.ashikamaji.ply.spike;

import android.app.Activity;
import android.content.res.AssetManager;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.webkit.ConsoleMessage;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import androidx.webkit.WebViewAssetLoader;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;

/**
 * The WebView threads spike (DESIGN.md, "The Android app"). The web export's
 * engine files and spike.html are in assets/www/, served two ways with the
 * headers a page needs to be cross-origin isolated:
 *   A: https://appassets.androidplatform.net/ (WebViewAssetLoader, headers added here);
 *   B: http://127.0.0.1:8765/ (a small HTTP server in this app, same headers).
 * spike.html runs A, then B, and reports both (on screen and in Logcat, tag PlySpike).
 */
public class MainActivity extends Activity {
    static final String TAG = "PlySpike";
    static final int PORT = 8765;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        WebView.setWebContentsDebuggingEnabled(true);
        startServer();

        WebView web = new WebView(this);
        setContentView(web);
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);

        WebViewAssetLoader loader = new WebViewAssetLoader.Builder()
                .addPathHandler("/", path -> asset(path))
                .build();
        web.setWebViewClient(new WebViewClient() {
            @Override
            public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest req) {
                return loader.shouldInterceptRequest(req.getUrl());
            }
        });
        web.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onConsoleMessage(ConsoleMessage m) {
                Log.i(TAG, m.message());
                return true;
            }
        });
        web.loadUrl("https://appassets.androidplatform.net/spike.html");
    }

    static final Map<String, String> TYPES = new HashMap<>();
    static {
        TYPES.put("html", "text/html");
        TYPES.put("js", "text/javascript");
        TYPES.put("mjs", "text/javascript");
        TYPES.put("wasm", "application/wasm");
        TYPES.put("css", "text/css");
        TYPES.put("json", "application/json");
        TYPES.put("txt", "text/plain");
        TYPES.put("svg", "image/svg+xml");
        TYPES.put("png", "image/png");
        TYPES.put("woff2", "font/woff2");
    }

    static String type(String path) {
        int dot = path.lastIndexOf('.');
        String t = dot < 0 ? null : TYPES.get(path.substring(dot + 1));
        return t == null ? "application/octet-stream" : t;
    }

    static Map<String, String> isolation() {
        Map<String, String> h = new HashMap<>();
        h.put("Cross-Origin-Opener-Policy", "same-origin");
        h.put("Cross-Origin-Embedder-Policy", "require-corp");
        h.put("Cross-Origin-Resource-Policy", "same-origin");
        h.put("Cache-Control", "no-store");
        return h;
    }

    /** Variant A: an asset with the isolation headers, or null (404). */
    WebResourceResponse asset(String path) {
        if (path.isEmpty() || path.endsWith("/")) path += "index.html";
        try {
            InputStream in = getAssets().open("www/" + path, AssetManager.ACCESS_STREAMING);
            return new WebResourceResponse(type(path), null, 200, "OK", isolation(), in);
        } catch (IOException e) {
            return null;
        }
    }

    /** Variant B: the same files over HTTP on 127.0.0.1 only. */
    void startServer() {
        Thread t = new Thread(() -> {
            try (ServerSocket server = new ServerSocket(PORT, 16, InetAddress.getByName("127.0.0.1"))) {
                while (true) {
                    Socket c = server.accept();
                    new Thread(() -> serve(c)).start();
                }
            } catch (IOException e) {
                Log.e(TAG, "server: " + e);
            }
        });
        t.setDaemon(true);
        t.start();
    }

    void serve(Socket c) {
        try (Socket sock = c) {
            BufferedReader r = new BufferedReader(new InputStreamReader(sock.getInputStream(), StandardCharsets.ISO_8859_1));
            String line = r.readLine();
            if (line == null) return;
            String[] parts = line.split(" ");
            while ((line = r.readLine()) != null && !line.isEmpty()) {
                // headers: not needed
            }
            String path = Uri.parse(parts.length > 1 ? parts[1] : "/").getPath();
            if (path == null) path = "/";
            path = path.substring(1);
            if (path.isEmpty() || path.endsWith("/")) path += "index.html";
            byte[] body;
            int status = 200;
            try (InputStream in = getAssets().open("www/" + path)) {
                ByteArrayOutputStream buf = new ByteArrayOutputStream();
                byte[] b = new byte[65536];
                int n;
                while ((n = in.read(b)) > 0) buf.write(b, 0, n);
                body = buf.toByteArray();
            } catch (IOException e) {
                status = 404;
                body = "not found".getBytes(StandardCharsets.UTF_8);
            }
            StringBuilder head = new StringBuilder();
            head.append("HTTP/1.1 ").append(status).append(status == 200 ? " OK" : " Not Found").append("\r\n");
            head.append("Content-Type: ").append(status == 200 ? type(path) : "text/plain").append("\r\n");
            head.append("Content-Length: ").append(body.length).append("\r\n");
            head.append("Connection: close\r\n");
            for (Map.Entry<String, String> h : isolation().entrySet()) head.append(h.getKey()).append(": ").append(h.getValue()).append("\r\n");
            head.append("\r\n");
            OutputStream out = sock.getOutputStream();
            out.write(head.toString().getBytes(StandardCharsets.ISO_8859_1));
            if (!"HEAD".equals(parts[0])) out.write(body);
            out.flush();
        } catch (IOException e) {
            Log.w(TAG, "serve: " + e);
        }
    }
}
