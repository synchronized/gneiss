# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""单独检查归档构建与失败保留，无需安装对照前端或图形设备。"""

from pathlib import Path
import subprocess
import sys
import tempfile


def check(tool, validator, tint):
    fixture = Path(__file__).with_name("blue.slang")
    text = fixture.read_bytes()
    identity = fixture.with_suffix(".slang.meta").read_bytes()
    with tempfile.TemporaryDirectory() as directory:
        candidate = Path(directory) / fixture.name
        meta = candidate.with_suffix(".slang.meta")
        output = candidate.with_suffix(".grshlib")

        def cook(data, ids, verifier):
            candidate.write_bytes(data)
            meta.write_bytes(ids)
            return subprocess.run([tool, candidate, output, validator, verifier])

        cook(text, identity, tint).check_returncode()
        saved = output.read_bytes()
        if not saved.startswith(b"GRSL"):
            raise ValueError("未生成 GRSL 归档")
        for data, ids, verifier in (
            (text, identity.replace(b"+ shader", b"- shader"), tint),
            (text.split(b'[shader("fragment")]')[0], identity, tint),
            (text + b'[shader("fragment")] float4 other() : SV_Target0 { return 0; }', identity, tint),
            (text + b" invalid {", identity, tint),
            (text, identity, Path(directory) / "missing-tint"),
        ):
            if cook(data, ids, verifier).returncode != 1 or output.read_bytes() != saved:
                raise ValueError("无效 Shader 输入未被拒绝或破坏了旧归档")
        cook(text, identity, tint).check_returncode()
        if output.read_bytes() != saved:
            raise ValueError("同一输入重复构建产生不同归档")
        package = candidate.parent / "package"
        cmd = [tool, candidate, package, validator, tint, "--package", "7"]
        candidate.write_bytes(text + b" invalid {")
        if subprocess.run(cmd).returncode != 1 or package.exists():
            raise ValueError("编译失败后暴露了分包")
        candidate.write_bytes(text)
        subprocess.run(cmd, check=True)
        part = package / "part-0.gnpk"
        packed = part.read_bytes()
        if saved not in packed or not (package / "assets.gnms").is_file():
            raise ValueError("分包未包含原始归档或缺少清单")
        if subprocess.run(cmd).returncode != 1 or part.read_bytes() != packed:
            raise ValueError("覆盖了已有分包目录")


if __name__ == "__main__":
    check(*sys.argv[1:])
