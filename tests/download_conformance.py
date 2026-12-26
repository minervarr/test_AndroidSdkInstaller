"""Conformance of download(): the Python reference and the C++ core (libcurl) against a local HTTP server.

Only 127.0.0.1 is used: no real network. The server supports Range and can be scripted to fail.
usage: python3 -B -I download_conformance.py REFERENCE_DIR PROBE_EXE ORACLE_PY
"""
import hashlib
import http.server
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

ref, probe, oracle = sys.argv[1:4]
BLOB = bytes((i * 7 + i // 13) % 251 for i in range(300_000))
SHA = hashlib.sha1(BLOB).hexdigest()


class State:
    fail_first = 0          # answer the first N requests with HTTP 500
    ignore_range = False    # answer 200 with the full body even when Range was asked
    requests = []


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        State.requests.append(self.headers.get("Range"))
        if State.fail_first > 0:
            State.fail_first -= 1
            self.send_response(500)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        rng = self.headers.get("Range")
        start = 0
        if rng and rng.startswith("bytes=") and not State.ignore_range:
            start = int(rng[6:].split("-")[0])
            if start >= len(BLOB):
                self.send_response(416)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {start}-{len(BLOB)-1}/{len(BLOB)}")
        else:
            self.send_response(200)
        body = BLOB[start:]
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
url = f"http://127.0.0.1:{server.server_address[1]}/f.zip"


def run(kind, dest, sha, size, force, part=None):
    if part is not None:
        Path(str(dest) + ".part").write_bytes(part)
    State.requests = []
    if kind == "py":
        cmd = [sys.executable, "-B", "-I", oracle, ref, "download", url, str(dest), sha, str(size), force]
    else:
        cmd = [probe, "download", url, str(dest), sha, str(size), force]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    return r.stdout.strip(), list(State.requests), r.returncode


failures = 0


def case(name, sha=SHA, size=len(BLOB), force="0", part=None, fail_first=0, ignore_range=False, expect=None):
    global failures
    results = {}
    for kind in ("py", "cpp"):
        with tempfile.TemporaryDirectory(prefix="sdkdl_") as d:
            State.fail_first, State.ignore_range = fail_first, ignore_range
            results[kind] = run(kind, Path(d) / "f.zip", sha, size, force, part)
    ok = results["py"] == results["cpp"] and results["py"][2] == 0
    if expect is not None:
        ok = ok and results["py"][0] == expect
    print(("[ ok ]" if ok else "[FAIL]"), name, "" if ok else results)
    failures += not ok


good = f"ok {len(BLOB)} {SHA}"
case("plain download", expect=good)
case("resume from a part file", part=BLOB[:100_000], expect=good)
case("server ignores Range", part=BLOB[:100_000], ignore_range=True, expect=good)
case("two HTTP 500 then success", fail_first=2, expect=good)
case("always HTTP 500", fail_first=99, expect="ERR DownloadError")
case("hash mismatch", sha="0" * 40, expect="ERR DownloadError")
case("complete part file needs no request", part=BLOB, expect=good)
case("oversized part file is dropped", part=BLOB + b"x" * 10, expect=good)
case("unknown size", size=0, expect=good)
server.shutdown()
print("download conformance:", "FAILED" if failures else "ok")
sys.exit(1 if failures else 0)
