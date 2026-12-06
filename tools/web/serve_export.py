"""Serve the web app's static export (web/out) with cross-origin isolation.

    cd web && npm run build && cd .. && python tools/web/serve_export.py [port]

Serves only web/out -- the build output: never the repo, which holds
bot/config.yml (the Lichess token). Binds 0.0.0.0 so a phone on the same
network can open http://<laptop IP>:<port>/ (default 8000: the origin the
phone's chrome://flags/#unsafely-treat-insecure-origin-as-secure entry
already trusts, see tools/wasm/serve.py). Sends COOP/COEP like Vercel will
(Weeks 12-13), which the engine's threads need.
"""
import http.server
import os
import socket
import sys

OUT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "web", "out"))


class Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map,
                      ".js": "text/javascript", ".wasm": "application/wasm"}

    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=OUT, **kwargs)

    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def list_directory(self, path):
        self.send_error(404, "no directory listings")
        return None

    def log_message(self, fmt, *args):
        pass


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8000
    if not os.path.exists(os.path.join(OUT, "index.html")) or not os.path.exists(os.path.join(OUT, "engine", "ply.wasm")):
        sys.exit(f"no export with the engine in {OUT}: npm run engine:fetch, then npm run build, in web/")
    try:
        ip = socket.gethostbyname(socket.gethostname())
    except OSError:
        ip = "<laptop IP>"
    print(f"serving {OUT}")
    print(f"laptop: http://localhost:{port}/   phone: http://{ip}:{port}/", flush=True)
    http.server.ThreadingHTTPServer(("0.0.0.0", port), Handler).serve_forever()


if __name__ == "__main__":
    main()
