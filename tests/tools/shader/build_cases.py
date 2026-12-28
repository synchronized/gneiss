# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""通过宿主工具构建对照样本，向目标机测试交付已验证的代码。"""

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent


def build(args, name, frontend, *, fail=False):
    path = args.output / f"{name}-{frontend}.json"
    stage = "vertex" if name == "triangle" else "fragment"
    cmd = [sys.executable, args.cooker, here / f"{name}.hlsl", path, "--stage", stage,
           "--frontend", frontend, "--compiler", args.compiler, "--validator", args.validator,
           "--dxc", args.dxc, "--slang", args.slang, "--tint", args.tint]
    if fail:
        saved = path.read_bytes()
        result = subprocess.run([*cmd, "--tint", here / "missing-tint"], capture_output=True)
        if result.returncode == 0 or path.read_bytes() != saved:
            raise ValueError("失败覆盖了原产物")
        return
    subprocess.run(cmd, check=True)
    return json.loads(path.read_bytes())


def emit(name, artifact):
    expected = []
    if name.startswith("material"):
        expected = [dict(group=0, binding=0, kind=0, fields=[[0, 16, 1, 0], [16, 32, 2, 16]])]
    if artifact["native"]["resources"] != expected:
        raise ValueError("绘制样本的反射与固定输入不一致")
    binary = base64.b64decode(artifact["spirv"], validate=True)
    words = ",".join(map(str, struct.unpack(f"<{len(binary)//4}I", binary)))
    return f"""#ifdef __EMSCRIPTEN__
inline constexpr auto {name} = gpu::shader_code::from_native<gpu::shader_format::wgsl>({json.dumps(artifact["wgsl"])});
#else
inline constexpr std::uint32_t {name}_words[] = {{{words}}};
inline constexpr auto {name} = gpu::shader_code::from_native<gpu::shader_format::spirv>({name}_words);
#endif
"""


def check_rejection(cooker, material):
    validate = runpy.run_path(str(cooker))["validate"]
    web = material["web"]
    resource, = web["resources"]
    for change in ({"binding": 1}, {"group": 1}, {"fields": [[0, 48, 3, 32]]},
                   {"fields": [[16, 48, 3, 16]]}, {"kind": 3}):
        wrong = dict(web, resources=[dict(resource, **change)])
        try:
            validate(material["native"], wrong, "fragment")
        except ValueError:
            continue
        raise ValueError(f"未拒绝错误反射 {change}")


def emit_package(output, prefix, names):
    manifest = (output / "assets.gnms").read_bytes()
    tag, count, digest = (output / "manifest.txt").read_text().splitlines()[-1].split()
    if (tag, count, digest) != ("GNMS1", str(len(names)), hashlib.sha256(manifest).hexdigest()):
        raise ValueError("Shader 分包清单校验失败")
    trusted = ",".join("std::byte{" + str(b) + "}" for b in bytes.fromhex(digest))
    arrays = {prefix + "_manifest": manifest}
    for i, name in enumerate(names):
        arrays[name] = (output / f"part-{i}.gnpk").read_bytes()
    return "".join("inline constexpr unsigned char " + name + "[]{" + ",".join(map(str, data))
                   + "};\n" for name, data in arrays.items()) + (
        "inline constexpr caors::sha256_digest " + prefix + "_digest{" + trusted + "};\n")


def forward_assets(args, root):
    result = ""
    surface = "granit/standard/slang/surface.slangh"
    if root:
        (root / surface).parent.mkdir(parents=True)
        (root / surface).write_bytes((args.headers / surface).read_bytes())
    for name, revision in (("forward_red", "4"), ("forward_green", "5"), ("forward_uv", "6")):
        if not root:
            result += (f"inline constexpr std::span<const unsigned char> {name}_manifest{{}}, "
                       + ", ".join(f"{name}_{i}{{}}" for i in range(4))
                       + f";\ninline constexpr caors::sha256_digest {name}_digest{{}};\n")
            continue
        if name == "forward_green":
            (root / "draw.json").write_bytes((root / "updated.json").read_bytes())
        path = root / name
        mapped = name == "forward_uv"
        stem = "mapped" if mapped else "standard"
        extra = ["--texture", root / "stripes.ppm"] if mapped else ["--mesh", root / "triangle.obj"]
        subprocess.run([args.asset, root / f"{stem}.slang", path, args.validator, args.tint,
                        "--package", revision, "--module", surface, "--template", root / f"{stem}.json",
                        "--material", root / ("stripe.json" if mapped else "draw.json"), *extra],
                       check=True)
        result += emit_package(path, name, [f"{name}_{i}" for i in range(4)])
    return result


def build_asset(args):
    if not args.asset:
        return ("inline constexpr std::span<const unsigned char> lighting{}, blue{}, blue_manifest{}, tinted_manifest{}, tinted_0{}, tinted_1{}, tinted_2{}, tinted_3{}, tinted_4{}, tinted_5{}, tinted_6{}, tinted_7{};\n"
                "inline constexpr std::span<const unsigned char> reload_manifest{}, reload_0{}, reload_1{}, reload_2{}, reload_3{}, reload_4{}, reload_5{}, reload_6{}, reload_7{};\n"
                "inline constexpr caors::sha256_digest blue_digest{}, tinted_digest{}, reload_digest{};\n"
                + forward_assets(args, None))
    source = here / "blue.slang"
    with tempfile.TemporaryDirectory(dir=args.output) as directory:
        light = Path(directory) / "lighting.grshlib"
        subprocess.run([args.asset, here / "lighting.slang", light, args.validator, args.tint],
                       check=True)
        output = Path(directory) / "package"
        subprocess.run([args.asset, source, output, args.validator, args.tint,
                        "--package", "1", "--module", "palette.slang",
                        "--module", "scale.slangh"], check=True)
        root = Path(directory)
        subprocess.run([args.material, args.validator, args.tint, root], check=True)
        tinted = root / "tinted"
        command = [args.asset, root / "tinted.slang", tinted, args.validator, args.tint,
                   "--package", "2", "--material", root / "surface.json"]
        if subprocess.run(command, capture_output=True).returncode == 0 or tinted.exists():
            raise ValueError("缺失材质模板时不应发布")
        command += ["--template", root / "base.json", "--texture", root / "green.ppm",
                    "--material", root / "inherited.json", "--material", root / "shared.json"]
        if subprocess.run(command, capture_output=True).returncode == 0 or tinted.exists():
            raise ValueError("缺失覆盖纹理时不应发布")
        command += ["--texture", root / "pink.ppm"]
        if subprocess.run(command, capture_output=True).returncode == 0 or tinted.exists():
            raise ValueError("缺少绘制项引用的 Shader 时不应发布")
        command += ["--shader", root / "other.slang"]
        meta = root / "tinted.slang.meta"
        settings = meta.read_bytes()
        for invalid in (settings.replace(b"R swap", b"R absent"),
                        settings + b"P swap vs alternate\n",
                        settings.replace(b"vs alternate", b"vs absent"),
                        settings.replace(b"P swap ", b"P unused "),
                        settings.replace(b"COLOR_MODE 0 ", b"COLOR_MODE - "),
                        settings.replace(b"COLOR_MODE 0 ", b"COLOR_MODE 2 "),
                        settings.replace(b"1 9 swap", b"2 9 swap"),
                        settings.replace(b"1 9 swap", b"1 9 soft")):
            meta.write_bytes(invalid)
            if subprocess.run(command, capture_output=True).returncode == 0 or tinted.exists():
                raise ValueError("非法程序、Feature 或未解析的绘制项不应发布")
        meta.write_bytes(settings)
        subprocess.run(command, check=True)
        # 保持 shared 的源和资产身份，只修改实例覆盖，重新构建完整固定依赖链。
        updated = root / "updated"
        (root / "shared.json").write_bytes((root / "surface.json").read_bytes())
        command[2] = updated
        command[command.index("--package") + 1] = "3"
        subprocess.run(command, check=True)
        return ("inline constexpr unsigned char lighting[]{" + ",".join(map(str, light.read_bytes()))
                + "};\n" + emit_package(output, "blue", ["blue"]) +
                emit_package(tinted, "tinted", [f"tinted_{i}" for i in range(8)]) +
                emit_package(updated, "reload", [f"reload_{i}" for i in range(8)]) +
                forward_assets(args, root))


def publish_header(output, lines):
    # 保留原有平台换行。完整生成后只替换有变化的头文件，避免在 Windows 上重复替换正在读取的文件。
    target = output / "shader_cases.h"
    content = "".join(lines).replace("\n", os.linesep).encode("utf8")
    if target.is_file() and target.read_bytes() == content:
        return
    candidate = output / "shader_cases.tmp"
    candidate.write_bytes(content)
    candidate.replace(target)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("standard", "headers", "cooker", "compiler", "validator", "dxc", "slang", "tint", "output"):
        parser.add_argument("--" + flag, required=True, type=Path)
    parser.add_argument("--asset", type=Path)
    parser.add_argument("--material", type=Path)
    args = parser.parse_args()
    args.output.mkdir(exist_ok=True, parents=True)
    frontends = ("dxc", "slang", "slang-glsl")
    materials = [build(args, "material", name) for name in frontends]
    if any(m[target] != materials[0][target]
           for target in ("native", "web") for m in materials[1:]):
        raise ValueError("不同前端的材质布局不一致")
    check_rejection(args.cooker, materials[0])
    for frontend in ("slang", "dxc"):
        build(args, "material", frontend, fail=True)
    archive = args.output / "standard.grshlib"
    subprocess.run([args.standard, "standard", "--target", "both", args.headers,
                    archive, args.validator, args.tint], check=True)
    library = archive.read_bytes()
    lines, cases = [build_asset(args), "inline constexpr unsigned char standard_library[]{\n"], []
    for offset in range(0, len(library), 32):
        lines.append(",".join(map(str, library[offset:offset + 32])) + ",\n")
    lines.append("};\n")
    for i, frontend in enumerate(frontends):
        for name in ("triangle", "red"):
            lines.append(emit(f"{name}_{i}", build(args, name, frontend)))
        cases.append(f'{{"{frontend}", triangle_{i}, red_{i}, false}}')
    for i, (frontend, shader) in enumerate(zip(frontends, materials)):
        lines.append(emit(f"material_{i}", shader))
        cases.append(f'{{"material-{frontend}", triangle_{i}, material_{i}, true}}')
    lines.append("inline constexpr shader_pair pairs[] = {" + ",".join(cases) + "};")
    publish_header(args.output, lines)


if __name__ == "__main__":
    main()
