"""Serve the web app's static export (web/out) with cross-origin isolation.

    cd web && npm run build && cd .. && python tools/web/serve_export.py [port] [--local] [--android]

--local binds 127.0.0.1 only (the Playwright tests use it), so nothing on
the network can reach the server.

Serves only web/out -- the build output: never the repo, which holds
bot/config.yml (the Lichess token). Binds 0.0.0.0 so a phone on the same
network can open http://<laptop IP>:<port>/ (default 8000: the origin the
phone's chrome://flags/#unsafely-treat-insecure-origin-as-secure entry
already trusts, see tools/wasm/serve.py). Sends COOP/COEP like Vercel will
(Weeks 12-13), which the engine's threads need, and gzips text, scripts and
ply.wasm like Vercel does: Lighthouse simulates a slow phone network from the
bytes actually sent, so an uncompressed test server made pages look up to
three times slower to download than they will be. Caches like vercel.json
says for HTML, the engine and sw.js: kept, but revalidated on every load
(an ETag; 304 when unchanged), so a second request for the same file (the
service worker's precache after the page's own) sends no body here either.
"""
import gzip
import http.server
import io
import os
import socket
import sys

# --android: the Android app's web content (web/out-android, npm run
# build:android) instead, for its browser tests with a fake bridge. Still
# only build output.
ANDROID = "--android" in sys.argv[1:]
OUT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "web", "out-android" if ANDROID else "out"))
COMPRESS = {".html", ".js", ".css", ".txt", ".json", ".svg", ".wasm", ".webmanifest", ".map"}
_gz = {}  # path -> (mtime, gzipped bytes)
LOG = os.environ.get("PLY_SERVE_LOG")


def gzipped(path):
    mtime = os.path.getmtime(path)
    hit = _gz.get(path)
    if not hit or hit[0] != mtime:
        with open(path, "rb") as f:
            hit = _gz[path] = (mtime, gzip.compress(f.read(), 6))
    return hit[1]


class Handler(http.server.SimpleHTTPRequestHandler):
    # HTTP/1.1, as Vercel answers: Chrome revalidates an HTTP/1.0 response
    # by its ETag never (it stored nothing here, and fetched every file whole
    # every time), so the cache behaved nothing like the live site's.
    protocol_version = "HTTP/1.1"
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                      ".js": "text/javascript", ".wasm": "application/wasm"}

    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=OUT, **kwargs)

    def end_headers(self):
        if not ANDROID:  # the app's page isn't isolated (it can't be in a WebView), and needn't be
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "public, max-age=0, must-revalidate")
        super().end_headers()

    def send_head(self):
        if "gzip" not in self.headers.get("Accept-Encoding", ""):
            return super().send_head()
        path = self.translate_path(self.path)  # inside OUT; query and fragment dropped
        if os.path.isdir(path):
            if not self.path.split("?", 1)[0].split("#", 1)[0].endswith("/"):
                return super().send_head()  # the redirect to the trailing slash
            path = os.path.join(path, "index.html")
        if os.path.splitext(path)[1] not in COMPRESS or not os.path.isfile(path):
            return super().send_head()
        st = os.stat(path)
        etag = f'"{st.st_mtime_ns:x}-{st.st_size:x}-gz"'
        if etag in [t.strip() for t in self.headers.get("If-None-Match", "").split(",")]:
            self.send_response(304)
            self.send_header("ETag", etag)
            self.send_header("Vary", "Accept-Encoding")
            self.end_headers()
            return None
        data = gzipped(path)
        self.send_response(200)
        self.send_header("ETag", etag)
        self.send_header("Content-Type", self.guess_type(path))
        self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Vary", "Accept-Encoding")
        self.end_headers()
        return io.BytesIO(data)

    def list_directory(self, path):
        self.send_error(404, "no directory listings")
        return None

    def log_message(self, fmt, *args):
        pass

    def log_request(self, code="-", size="-"):
        # PLY_SERVE_LOG=<file>: one line per request ("GET /engine/ply.wasm 304"),
        # for the tests that count what the browser really downloads.
        if LOG:
            with open(LOG, "a", encoding="utf-8") as f:
                f.write(f"{self.command} {self.path} {getattr(code, 'value', code)}\n")


def main():
    args = [a for a in sys.argv[1:] if a not in ("--local", "--android")]
    local = "--local" in sys.argv[1:]
    port = int(args[0]) if args else 8000
    if ANDROID and not os.path.exists(os.path.join(OUT, "index.html")):
        sys.exit(f"no Android export in {OUT}: npm run build:android, in web/")
    if not ANDROID and (not os.path.exists(os.path.join(OUT, "index.html")) or not os.path.exists(os.path.join(OUT, "engine", "ply.wasm"))):
        sys.exit(f"no export with the engine in {OUT}: npm run engine:fetch, then npm run build, in web/")
    try:
        ip = socket.gethostbyname(socket.gethostname())
    except OSError:
        ip = "<laptop IP>"
    print(f"serving {OUT}")
    if local:
        print(f"local only: http://127.0.0.1:{port}/", flush=True)
    else:
        print(f"laptop: http://localhost:{port}/   phone: http://{ip}:{port}/", flush=True)
    http.server.ThreadingHTTPServer(("127.0.0.1" if local else "0.0.0.0", port), Handler).serve_forever()


if __name__ == "__main__":
    main()
