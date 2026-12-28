# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""离线编译一个独立入口，双目标校验通过后原子替换候选产物。"""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import tempfile


def run(*args):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE).stdout


def compatible(native, web):
    """允许 Tint 把连续、无填充的 16 字节 Uniform 槽合并为一个数组。"""
    if native == web:
        return True
    # Granit 的 binding_kind::uniform_buffer 编号为零。
    if native["kind"] != 0 or native["fields"] == []:
        return False
    offset = 0
    for start, size, count, stride in native["fields"]:
        if (start != offset or count < 1 or size != 16 * count
                or stride not in ((0, 16) if count == 1 else (16,))):
            return False
        offset += size
    return web == dict(native, fields=[[0, offset, offset // 16, 16]])


def validate(native, web, stage):
    if native["stage"] != stage or native["entry"] != "main":
        raise ValueError("入口与编译请求不匹配")
    if native != dict(web, resources=native["resources"]):
        raise ValueError("双目标入口或工作组不一致")
    left, right = native["resources"], web["resources"]
    if len(left) != len(right) or not all(compatible(a, b) for a, b in zip(left, right)):
        raise ValueError("双目标绑定或成员布局不一致")


def cook(args):
    if args.source.resolve() == args.output.resolve():
        raise ValueError("输出不得覆盖源码")
    with tempfile.TemporaryDirectory(dir=args.output.parent) as tmp:
        root = Path(tmp)
        source = root / "source.hlsl"
        source.write_bytes(args.source.read_bytes())
        spv, wgsl, back = root / "code.spv", root / "code.wgsl", root / "back.spv"
        if args.frontend == "slang":
            run(args.compiler, "compile", source, args.stage, spv, wgsl)
        elif args.frontend == "dxc":
            profile = {"vertex": "vs_6_0", "fragment": "ps_6_0", "compute": "cs_6_0"}
            run(args.dxc, "-spirv", "-fspv-target-env=vulkan1.1", "-T", profile[args.stage],
                "-E", "main", "-Fo", spv, source)
            run(args.validator, "--target-env", "vulkan1.1", spv)
            run(args.tint, "--input-format", "spirv", "--format", "wgsl",
                "--validate", "-o", wgsl, spv)
        else:
            command = [args.slang, source, "-entry", "main", "-stage", args.stage]
            run(*command, "-target", "spirv", "-profile", "spirv_1_3",
                "-emit-spirv-via-glsl", "-o", spv)
            run(*command, "-target", "wgsl", "-o", wgsl)
        check = runpy.run_path(str(Path(__file__).with_name("validate.py")))["validate"]
        back.write_bytes(check(spv, wgsl, args.tint, args.validator))

        def inspect(path):
            raw = run(args.compiler, "inspect", path)
            try:
                return json.loads(raw)
            except ValueError as error:
                raise ValueError(f"{path.name} 反射结果无效 ({len(raw)} 字节) {raw[:160]!r}") from error

        native, web = inspect(spv), inspect(back)
        validate(native, web, args.stage)
        result = dict(frontend=args.frontend, variant=args.variant,
                      source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                      spirv=base64.b64encode(spv.read_bytes()).decode("ascii"),
                      wgsl=wgsl.read_text(encoding="utf8"), native=native, web=web)
        candidate = root / "artifact.json"
        candidate.write_text(json.dumps(result, sort_keys=True), encoding="utf8")
        candidate.replace(args.output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--stage", required=True, choices=["vertex", "fragment", "compute"])
    parser.add_argument("--frontend", required=True, choices=["dxc", "slang", "slang-glsl"])
    parser.add_argument("--variant", type=int, default=0)
    parser.add_argument("--compiler", required=True)
    parser.add_argument("--dxc", default="dxc")
    parser.add_argument("--slang", default="slangc")
    parser.add_argument("--tint", default="tint")
    parser.add_argument("--validator", default="spirv-val")
    options = parser.parse_args()
    try:
        if not 0 <= options.variant < 2**32:
            raise ValueError("变体编号超出范围")
        cook(options)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")
