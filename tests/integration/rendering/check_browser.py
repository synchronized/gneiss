# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""用独立浏览器上下文分别验证时间戳采集和禁用降级。"""

import argparse
import http.server
import subprocess
import tempfile
import threading
from pathlib import Path
from urllib.parse import urlsplit


def run(directory, chrome, disabled, shaders=False, shader_asset=False, loss=False, knight=False):
    done = threading.Event()
    output = []

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            path = urlsplit(self.path).path
            if path == "/":
                args = b"['--loss']" if loss else (b"['--disabled']" if disabled else b"[]")
                body = b"""<canvas id="target" width="64" height="64"></canvas><script>
                let signalLoss;
                if (ARGS.includes('--loss')) {
                    const getLost = Object.getOwnPropertyDescriptor(GPUDevice.prototype, 'lost').get;
                    const simulated = new Promise(resolve => { signalLoss = resolve; });
                    Object.defineProperty(GPUDevice.prototype, 'lost', {get() {
                        return Promise.race([getLost.call(this), simulated]);
                    }});
                }
                var lines = [];
                function report(s) {
                    lines.push(s);
                    if (s === 'INJECT_DEVICE_LOSS')
                        signalLoss({reason:'unknown', message:'test device loss'});
                    if (s === 'GNEISS_GPU_DONE' || s === 'ABORT')
                        fetch('/result', {method:'POST', body:lines.join(String.fromCharCode(10))});
                }
                window.onerror = function(s) { report(s); report('ABORT'); };
                var Module = {arguments: ARGS, print:report, printErr:report,
                              onAbort: () => report('ABORT')};
                </script><script src="gneiss_gpu_test.js"></script>""".replace(
                    b"ARGS", args)
                mime = "text/html"
            elif path in ("/gneiss_gpu_test.js", "/gneiss_gpu_test.wasm"):
                body = (directory / path[1:]).read_bytes()
                mime = "application/wasm" if path.endswith(".wasm") else "text/javascript"
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", mime)
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            message = self.rfile.read(int(self.headers["Content-Length"])).decode()
            output.extend(message.splitlines())
            self.send_response(204)
            self.end_headers()
            if "GNEISS_GPU_DONE" in output or "ABORT" in output:
                done.set()

    with http.server.HTTPServer(("127.0.0.1", 0), Handler) as server, tempfile.TemporaryDirectory(
        ignore_cleanup_errors=True
    ) as profile:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        with subprocess.Popen(
            [chrome, "--headless", "--no-first-run",
             f"--user-data-dir={profile}", f"http://127.0.0.1:{server.server_port}/"],
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        ) as process:
            try:
                done.wait(35)
            finally:
                process.terminate()
                server.shutdown()
    print(output)
    if loss:
        for marker in ("INJECT_DEVICE_LOSS", "TARGET_DRAINED", "DEVICE_LOSS_DRAINED", "GNEISS_GPU_DONE"):
            if output.count(marker) != 1:
                raise SystemExit(f"设备丢失验收未完成 {marker}")
        return
    if knight and output.count("SHADER_OK=knight") != 1:
        raise SystemExit("骑士蒙皮对照未完成")
    if shader_asset:
        for name in ("blue-asset", "material-inherited", "material-shared", "material-mixed", "material-edited",
                     "material-local", "material-external", "material-reloaded", "material-override",
                     "material-swap", "material-cross", "material-depth-rejected",
                     "material-alpha", "material-repeat", "lighting", "skin", "forward", "forward-package",
                     "pick", "pick-mask", "pick-switch", "draw-retired", "forward-lod", "forward-uv1", "forward-slot", "forward-reload"):
            if output.count(f"SHADER_OK={name}") != 1:
                raise SystemExit(f"未完成 Shader 资产绘制 {name}")
    if shaders:
        for name in ("dxc", "slang", "slang-glsl", "material-dxc", "material-slang", "material-slang-glsl"):
            if output.count(f"SHADER_OK={name}") != 1:
                raise SystemExit(f"着色器绘制未完成 {name}")
    expected = "GPU_RESULT=untimed" if disabled else "GPU_RESULT=timed"
    if "GNEISS_GPU_DONE" not in output or expected not in output:
        raise SystemExit(f"缺少浏览器验收结果 {expected}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--chrome", required=True)
    parser.add_argument("--shaders", action="store_true")
    parser.add_argument("--shader-asset", action="store_true")
    parser.add_argument("--knight", action="store_true", help="要求完成真实骑士蒙皮对照")
    args = parser.parse_args()
    if args.knight and not (args.shader_asset and args.shaders):
        parser.error("--knight 需要 --shaders 和 --shader-asset")
    for off in (False, True):
        run(args.build / "tests/integration/rendering", args.chrome, off, args.shaders, args.shader_asset, knight=args.knight)
    run(args.build / "tests/integration/rendering", args.chrome, False, loss=True)
