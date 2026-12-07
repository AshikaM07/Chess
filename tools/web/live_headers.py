"""Checks a deployed Ply's headers (DESIGN.md Weeks 12-13): what the engine
needs to start and what the caching plan says, as the server really sends it.

    python tools/web/live_headers.py https://ply-chess-engine.vercel.app

A preview behind Vercel Authentication needs VERCEL_AUTOMATION_BYPASS_SECRET
in the environment. Exits 1 with every failure listed.
"""
import json
import os
import re
import sys
import urllib.error
import urllib.request

BASE = sys.argv[1].rstrip("/")
HEADERS = {"User-Agent": "ply-live-check", "Accept-Encoding": "br, gzip"}
if os.environ.get("VERCEL_AUTOMATION_BYPASS_SECRET"):
    HEADERS["x-vercel-protection-bypass"] = os.environ["VERCEL_AUTOMATION_BYPASS_SECRET"]


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


opener = urllib.request.build_opener(NoRedirect)
failures = []


def get(path, plain=False):
    # plain: uncompressed, to read the body (urllib can't decode br).
    req = urllib.request.Request(BASE + path, headers={**HEADERS, "Accept-Encoding": "identity"} if plain else HEADERS)
    try:
        with opener.open(req, timeout=30) as r:
            return r.status, r.headers, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.headers, b""


def expect(what, ok, got):
    print(f"{'ok  ' if ok else 'FAIL'} {what}: {got}")
    if not ok:
        failures.append(what)


status, h, body = get("/", plain=True)
expect("/ is 200", status == 200, status)
html = body
for path in ["/", "/play/", "/analysis/", "/engine/ply.wasm", "/engine/ply.js", "/engine/ply-worker.js", "/sw.js", "/manifest.webmanifest"]:
    status, h, _ = get(path)
    expect(f"{path} is 200", status == 200, status)
    expect(f"{path} COOP same-origin", h.get("Cross-Origin-Opener-Policy") == "same-origin", h.get("Cross-Origin-Opener-Policy"))
    expect(f"{path} COEP require-corp", h.get("Cross-Origin-Embedder-Policy") == "require-corp", h.get("Cross-Origin-Embedder-Policy"))
    if path.startswith("/engine/") or path in ("/sw.js", "/manifest.webmanifest") or path.endswith("/"):
        cc = h.get("Cache-Control", "")
        expect(f"{path} revalidated on every load", "max-age=0" in cc or "no-cache" in cc, cc)

_, h, _ = get("/engine/ply.wasm")
expect("ply.wasm is application/wasm", (h.get("Content-Type") or "").startswith("application/wasm"), h.get("Content-Type"))
expect("ply.wasm is compressed", h.get("Content-Encoding") in ("br", "gzip"), h.get("Content-Encoding"))
_, h, _ = get("/manifest.webmanifest")
expect("manifest is application/manifest+json", (h.get("Content-Type") or "").startswith("application/manifest+json"), h.get("Content-Type"))

# The Android app's version check reads this once a day (DESIGN.md).
status, h, body = get("/version.json", plain=True)
try:
    v = json.loads(body)
except ValueError:
    v = {}
expect("/version.json is 200", status == 200, status)
expect("/version.json has version, commit and a commit count", isinstance(v.get("version"), str) and isinstance(v.get("commit"), str) and isinstance(v.get("commits"), int) and v["commits"] > 1, v)
cc = h.get("Cache-Control", "")
expect("/version.json revalidated on every load", "max-age=0" in cc or "no-cache" in cc, cc)

status, h, _ = get("/play")
expect("/play redirects to /play/", status in (301, 308) and h.get("Location") in ("/play/", BASE + "/play/"), f"{status} {h.get('Location')}")

# /_next/static's file names carry their content's hash: cached for a year.
m = re.search(rb'/_next/static/[^"\']+\.js', html or b"")
if m:
    status, h, _ = get(m.group(0).decode())
    expect("/_next/static is immutable for a year", status == 200 and "immutable" in h.get("Cache-Control", "") and "max-age=31536000" in h.get("Cache-Control", ""), f"{status} {h.get('Cache-Control')}")
else:
    expect("Home links a /_next/static script", False, "none found")

print(f"\n{len(failures)} failure(s)" if failures else "\nLIVE HEADERS OK")
sys.exit(1 if failures else 0)
