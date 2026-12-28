# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""用本地 HTTP 夹具和独立的无头浏览器验证真实 Fetch。"""

import argparse
import re
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import subprocess
import tempfile
import threading


def run(build, chrome):
    assets = build / "tests/integration/caors"
    script = (assets / "gneiss_browser_io.js").read_bytes()
    wasm = (assets / "gneiss_browser_io.wasm").read_bytes()
    requests = set()
    complete = threading.Event()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path == "/":
                page = b"""
                <body><img src="/wait"><script>
                function report() {fetch("/complete");}
                onerror = (m,s,l,c,e) => {console.error(e.stack);document.body.textContent=m; report();};
                var Module = {printErr: m => console.error(m)};
                const originalFetch = window.fetch.bind(window);
                window.fetch = async (...args) => {
                  const response = await originalFetch(...args);
                  if (response.url.includes("/files/")) {
                    Module.firstHeader ??= performance.now();
                  }
                  if (response.url.endsWith("/files/slow")) Module.slowHeaders = true;
                  if (response.url.endsWith("/files/pending")) Module.pendingHeaders = true;
                  return response;
                };
                new MutationObserver(() => {
                  if(document.body.textContent.startsWith("GNEISS_RESULT=")) report();
                }).observe(document.body, {childList:true});
                </script><script src="/io.js"></script>"""
                return self.reply(200, page, "text/html")
            if self.path == "/favicon.ico":
                return self.reply(204, b"", "image/x-icon")
            if self.path == "/wait":
                complete.wait(12)
                return self.reply(204, b"", "text/plain")
            if self.path == "/complete":
                complete.set()
                return self.reply(204, b"", "text/plain")
            if self.path == "/io.js":
                return self.reply(200, script, "text/javascript")
            if self.path == "/gneiss_browser_io.wasm":
                return self.reply(200, wasm, "application/wasm")
            if not self.path.startswith("/files/"):
                return self.send_error(404)
            scene = self.path in {"/files/scene", "/files/pending"}
            interval = "0-14" if scene else "2-4"
            if self.headers.get("Range") != "bytes=" + interval or self.headers.get("If-Match") != '"v1"':
                return self.send_error(400)
            name = self.path[7:]
            requests.add(name)
            status = {"ignored": 200, "gone": 416}.get(name, 206)
            body = b"cdef" if name == "large" else b"cde"
            if scene:
                body = b'{"revision":53}'
            self.send_response(status)
            self.send_header("Content-Range", f"bytes {interval}/{15 if scene else 8}")
            self.send_header("ETag", '"v2"' if name == "changed" else '"v1"')
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body[:1])
                self.wfile.flush()
                if name in {"slow", "pending"}:
                    complete.wait(12)
                self.wfile.write(body[1:])
            except (ConnectionResetError, BrokenPipeError, ConnectionAbortedError):
                pass

        def reply(self, status, body, kind):
            self.send_response(status)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if body:
                self.wfile.write(body)

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server, tempfile.TemporaryDirectory(
        ignore_cleanup_errors=True
    ) as profile:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            result = subprocess.run(
                [
                    chrome, "--headless", "--disable-gpu", "--no-first-run",
                    "--disable-background-networking", f"--user-data-dir={profile}",
                    "--enable-logging=stderr", "--dump-dom",
                    f"http://127.0.0.1:{server.server_port}/",
                ],
                capture_output=True, timeout=35, check=True,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
        finally:
            server.shutdown()
    if b"GNEISS_RESULT=0" not in result.stdout or requests != {
        "item%20%25", "ignored", "gone", "large", "changed", "slow", "scene", "pending"
    }:
        raise SystemExit(f"浏览器读取失败 {requests} {result.stdout[-250:]} {result.stderr[-1900:]}")
    timing = re.search(rb"GNEISS_RESULT=0 turns=\d+ sync_ms=[\d.]+ gap_ms=[\d.]+ callback_ms=[\d.]+", result.stdout)
    if not timing:
        raise SystemExit("缺少宿主计时数据")
    print(timing.group().decode())
    print("浏览器区间、上限、版本、取消和回调排空通过")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--chrome", default="chrome")
    args = parser.parse_args()
    run(args.build, args.chrome)
