# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""仅转换固定版本的 KayKit Knight，按同一顶点顺序输出静态预制体和蒙皮输入。"""

import hashlib
import json
import struct
import sys
import uuid
from pathlib import Path

from layout import resolve

source, folder = map(Path, sys.argv[1:])
data = source.read_bytes()
if hashlib.sha256(data).hexdigest() != "60428e3abc09ba83e595d256e3af8c5c976b46cdae599f0802fc82b4a3445168":
    raise ValueError("Knight.glb 与固定版本不符")
folder.mkdir(parents=True, exist_ok=True)
size = struct.unpack_from("<I", data, 12)[0]
doc = json.loads(data[20:20 + size])
binary = data[28 + size:]
skin = doc["skins"][0]
joints = skin["joints"]
paths = ["translation", "rotation", "scale"]


def read(index):
    a = doc["accessors"][index]
    view = doc["bufferViews"][a["bufferView"]]
    start = view.get("byteOffset", 0) + a.get("byteOffset", 0)
    lanes = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[a["type"]]
    item = struct.Struct("<" + {5126: "f", 5123: "H", 5121: "B"}[a["componentType"]] * lanes)
    return [item.unpack_from(binary, start + i * view.get("byteStride", item.size))
            for i in range(a["count"])]


positions, normals, uv, indices, bones, weights = [], [], [], [], [], []
for node in doc["nodes"]:
    if node.get("skin") != 0:
        continue
    for primitive in doc["meshes"][node["mesh"]]["primitives"]:
        offset = len(positions)
        indices.extend((offset + i,) for i, in read(primitive["indices"]))
        for dest, attr in zip((positions, normals, uv, bones, weights),
                              ("POSITION", "NORMAL", "TEXCOORD_0", "JOINTS_0", "WEIGHTS_0"), strict=True):
            dest.extend(read(primitive["attributes"][attr]))

# 输出一张共享网格，两份独立变换。全程保留原始索引和纹理坐标。
blob = bytearray()
views, accessors = [], []


def append(block):
    blob.extend(bytes(-len(blob) % 4))
    views.append(dict(buffer=0, byteOffset=len(blob), byteLength=len(block)))
    blob.extend(block)
    return len(views) - 1


for values, layout, kind in [(positions, "3f", "VEC3"), (normals, "3f", "VEC3"),
                             (uv, "2f", "VEC2"), (indices, "H", "SCALAR")]:
    view = append(b"".join(struct.pack("<" + layout, *v) for v in values))
    accessors.append(dict(bufferView=view, componentType=5123 if layout == "H" else 5126,
                          count=len(values), type=kind))
accessors[0].update(min=list(map(min, zip(*positions))), max=list(map(max, zip(*positions))))
image = doc["images"][0]
view = doc["bufferViews"][image["bufferView"]]
start = view.get("byteOffset", 0)
image["bufferView"] = append(binary[start:start + view["byteLength"]])
material = doc["materials"][0]
def uid(name):
    return str(uuid.uuid5(uuid.NAMESPACE_URL, "gneiss/knight/" + name))


result = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0], extras=dict(gneiss_prefab_id=uid("scene")))],
              nodes=[dict(name="Knights", children=[1, 2], extras=dict(gneiss_id=uid("root")))] +
                    [dict(name=name, mesh=0, translation=[x, -0.85, 0],
                          extras=dict(gneiss_id=uid(name), gneiss_renderer_id=uid(name + "mesh")))
                     for name, x in [("Left", -0.85), ("Right", 0.85)]],
              meshes=[dict(name="Knight", primitives=[dict(indices=3, material=0,
                           attributes=dict(POSITION=0, NORMAL=1, TEXCOORD_0=2))])],
              accessors=accessors, bufferViews=views, buffers=[dict(byteLength=len(blob))],
              images=[image], textures=[dict(source=0)], materials=[material])


def chunk(tag, value, pad):
    value += pad * (-len(value) % 4)
    return struct.pack("<I4s", len(value), tag) + value


def write_prefab(name):
    chunks = chunk(b"JSON", json.dumps(result, separators=(",", ":")).encode(), b" ")
    chunks += chunk(b"BIN\0", blob, b"\0")
    (folder / name).write_bytes(struct.pack("<4sII", b"glTF", 2, 12 + len(chunks)) + chunks)


write_prefab("knight.glb")
result["nodes"] = [dict(name="Knight", mesh=0, extras=dict(
    gneiss_id=uid("single"), gneiss_renderer_id=uid("singlemesh")))]
result["scenes"][0]["extras"]["gneiss_prefab_id"] = uid("single_scene")
write_prefab("solo.glb")

# 轨道固定为完整的 LINEAR TRS。紧凑下标只用于本次一起生成的输入。
schema = json.loads(Path(__file__).with_name("assets").joinpath("joints.json").read_text("utf-8"))
joints, order, inverse, bones, layout = resolve(
    schema, doc["nodes"], joints, read(skin["inverseBindMatrices"]), bones)
with (folder / "tracks.h").open("w", encoding="utf-8", newline="\n") as tracks:
    tracks.write(f'constexpr char track_layout[] = "{layout}";\n')
    for name in ["Idle", "Walking_A"]:
        clip = next(a for a in doc["animations"] if a["name"] == name)
        tracks.write("constexpr key " + name + "[] = {\n")
        for channel in clip["channels"]:
            sampler = clip["samplers"][channel["sampler"]]
            target = channel["target"]
            for (time,), value in zip(read(sampler["input"]), read(sampler["output"]), strict=True):
                row = [joints.index(target["node"]), paths.index(target["path"]), time, *value]
                tracks.write("{" + ",".join(str(v) if isinstance(v, int) else repr(v) + "f" for v in row) + "},\n")
        tracks.write("};\n")

with (folder / "binding.h").open("w", encoding="utf-8", newline="\n") as binding:
    def table(name, values, kind="float"):
        binding.write("constexpr " + kind + " " + name + "[][" + str(len(values[0])) + "] = {\n")
        for row in values:
            binding.write("{" + ",".join(repr(v) + ("f" if kind == "float" else "") for v in row) + "},\n")
        binding.write("};\n")

    binding.write(f'constexpr char mesh_layout[] = "{layout}";\n')
    binding.write("constexpr int parent[] = {" + ",".join(map(str, order)) + "};\n")
    table("inverse_bind", inverse)
    table("bones", bones, "unsigned")
    table("weights", weights)
    table("positions", positions)
    table("normals", normals)
    table("texcoords", uv)
    table("indices", indices, "unsigned")
