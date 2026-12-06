"""Serve the WASM check page with cross-origin isolation (Phase 3, Weeks 1-2).

    python tools/wasm/serve.py [port]        (default 8000)

Copies exactly four files into a fresh temporary directory and serves only
that directory -- never the repo, which holds bot/config.yml (the Lichess
token):
    web/public/engine/ply-worker.js, web/public/engine/ply.js, web/public/engine/ply.wasm,
    tools/wasm/test.html (served as index.html)
Every response carries COOP/COEP, which browsers require before they allow
SharedArrayBuffer (Emscripten's pthreads).

Browsers also require a secure origin for that: http://localhost works on
this laptop. A phone on the same Wi-Fi reaches http://<laptop IP>:<port>,
which is not secure, so on the phone either use `adb reverse tcp:<port>
tcp:<port>` and open http://localhost:<port>, or add the URL in Chrome at
chrome://flags/#unsafely-treat-insecure-origin-as-secure.
"""
import http.server
import os
import shutil
import socket
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
FILES = {
    "ply-worker.js": os.path.join(ROOT, "web", "public", "engine", "ply-worker.js"),
    "ply.js": os.path.join(ROOT, "web", "public", "engine", "ply.js"),
    "ply.wasm": os.path.join(ROOT, "web", "public", "engine", "ply.wasm"),
    "index.html": os.path.join(ROOT, "tools", "wasm", "test.html"),
}


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                      ".js": "text/javascript", ".wasm": "application/wasm"}

    def do_GET(self):
        # test.html reports each result line as GET /log?<line>: print it
        # here so a phone or emulator run can be read on the laptop.
        if self.path.startswith("/log?"):
            from urllib.parse import unquote
            print(f"RESULT {self.client_address[0]}: {unquote(self.path[5:])}", flush=True)
            self.send_response(204)
            self.end_headers()
            return
        super().do_GET()

    def log_message(self, fmt, *args):
        pass  # only RESULT lines; the request log was noise

    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8000
    stage = tempfile.mkdtemp(prefix="ply-wasm-")
    for name, src in FILES.items():
        if not os.path.exists(src):
            sys.exit(f"missing {src} (build ply_wasm and copy ply.js/ply.wasm into web/public/engine/ first)")
        shutil.copy(src, os.path.join(stage, name))
    os.chdir(stage)
    try:
        ip = socket.gethostbyname(socket.gethostname())
    except OSError:
        ip = "<laptop IP>"
    print(f"serving {sorted(FILES)} from {stage}")
    print(f"laptop: http://localhost:{port}/   phone (see docstring): http://{ip}:{port}/")
    http.server.ThreadingHTTPServer(("0.0.0.0", port), Handler).serve_forever()


if __name__ == "__main__":
    main()
