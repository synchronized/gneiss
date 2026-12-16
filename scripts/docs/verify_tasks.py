# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""核对重建任务图，按需生成任务表和反向索引。"""

import argparse
import json
import re
from graphlib import TopologicalSorter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2] / "docs" / "engineering" / "checklists"
HEADER = """<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

<!-- 由 scripts/docs/verify_tasks.py 从 tasks.json 生成。 -->

"""
# 固定原始编号段，允许在同阶段内并行推进。
STAGES = [
    [(0, 6)], [(20, 29), (40, 51)], [(70, 80), (100, 115), (150, 163)],
    [(190, 201), (230, 240), (270, 274), (300, 312)], [(350, 362)],
    [(390, 400), (430, 438), (470, 477)], [(500, 503), (505, 508), (510, 517)],
    [(540, 553)], [(580, 592), (630, 640)], [(670, 680), (699, 699)],
]
SPECIAL = {639: "可选", 640: "后续", 699: "汇总"}
COUNTS = {"GP": 12, "BV": 6, "接入.CI": 9, "路线.CI": 11, "共享.CI": 12,
          "IV": 3, "UV": 3, "TV": 3, "SV": 6, "EIV": 5}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def design_path(name):
    return "scenarios.md" if name == "scenarios" else f"../../design/{name}.md"


def validate(data):
    stages = {i: f"GM{n:02}" for n, blocks in enumerate(STAGES)
              for a, b in blocks for i in range(a, b + 1)}
    checks = {f"{prefix}{i:02}" for prefix, count in COUNTS.items()
              for i in range(1, count + 1)}
    require(checks == data["checks"].keys() and all(data["checks"].values()), "检查项定义不完整")
    for family, names in data["families"].items():
        require(names and all((ROOT / design_path(x)).is_file() for x in names), family)
    rows = {}
    graph = {}
    for t in data["tasks"]:
        key = t["id"]
        require(re.fullmatch(r"GNEISS-[0-9]{3}", key), key)
        i = int(key[7:])
        require(i not in rows and i in stages, f"{key} 重复或越界")
        require(t["gate"] == stages[i] and t["kind"] == SPECIAL.get(i, "必需"), key)
        require(t["group"] in data["groups"], key)
        for field in ("scope", "contract", "acceptance"):
            require(t[field].strip() and not re.search(r"[|\r\n]", t[field]), f"{key} {field}")
        for field in ("checks", "families"):
            values = t[field]
            require(len(set(values)) == len(values) and set(values) <= data[field].keys(),
                    f"{key} {field}")
        require(t["families"], f"{key} 缺领域")
        prefixes = {code for family in t["families"] for code in family.split("/")}
        for token in t["contract"].split("/"):
            if re.match(r"^(?:.*\.CI|CI|GP|BV|IV|UV|TV|SV|EIV)(?=\d|$)", token):
                require(token in t["checks"], f"{key} 未映射 {token}")
            elif token != "现场审计":
                code = token.split(".")[-1]
                prefix = re.split(r"\d|-D\d", code)[0]
                require(code.split("-D")[0] in prefixes or prefix in prefixes, f"{key} 缺契约族 {code}")
        edges = t["requires"] + t["evidence"]
        require(all(type(x) is int and x in stages for x in edges), f"{key} 未知前置")
        require(len(edges) == len(set(edges)), f"{key} 重复前置")
        require(bool(edges) == (i != 0), f"{key} 起点错误")
        rows[i] = t
        graph[i] = edges
    require(rows.keys() == stages.keys(), f"缺任务 {stages.keys() - rows.keys()}")
    require({t["group"] for t in rows.values()} == data["groups"].keys(), "分组缺少任务")
    for field in ("checks", "families"):
        used = {x for t in rows.values() for x in t[field]}
        require(used == data[field].keys(), f"无任务覆盖 {data[field].keys() - used}")

    closure = {}
    for i in TopologicalSorter(graph).static_order():
        closure[i] = set(graph[i]).union(*(closure[j] for j in graph[i]))
        if i not in SPECIAL and i > 20 and i != 28:
            require(28 in closure[i], f"{i} 缺测试入口")
    require(not (closure[670] & {26, 27, *range(350, 363)}), "无设备路径引入窗口或渲染")
    require({"GP01", "GP03"} <= set(rows[240]["checks"]), "双 World 共载验收不完整")
    require("GP08" not in rows[679]["checks"] and "RL13" in rows[679]["contract"].split("/"),
            "跨域退出需核对接纳与排空")
    required = rows.keys() - SPECIAL.keys()
    require(closure[680] == required - {680}, f"候选覆盖差异 {closure[680] ^ (required - {680})}")
    require(rows[699]["evidence"] == [680] and not rows[699]["requires"], "汇总须引用候选复验")


def ids(numbers):
    return "、".join(f"{i:03}" for i in numbers) or "—"


def render(data):
    validate(data)
    rows = sorted(data["tasks"], key=lambda t: t["id"])
    tasks = [HEADER + "# 重建任务清单", "",
             "[使用说明](reconstruction.md) · [验收映射](coverage.md) · [场景](scenarios.md)", "",
             "编号统一带 GNEISS- 前缀。前置和证据栏只写尾号。全部条目均为目标范围。", ""]
    for group, exclude in data["groups"].items():
        members = [t for t in rows if t["group"] == group]
        tasks.extend([f"## {members[0]['gate']} {group}", "", exclude + "。", "",
                      "| 任务 | 范围 | 类别 | 前置 | 证据 | 契约 | 判定条件 |",
                      "| --- | --- | --- | --- | --- | --- | --- |"])
        for t in members:
            tasks.append(f"| {t['id']} | {t['scope']} | {t['kind']} | {ids(t['requires'])} | "
                         f"{ids(t['evidence'])} | {t['contract']} | {t['acceptance']} |")
        tasks.append("")

    coverage = [HEADER + "# 重建验收映射", "",
                "[使用说明](reconstruction.md) · [任务清单](tasks.md) · [场景](scenarios.md)", "",
                "编号只写任务尾号。同一任务可以覆盖多个检查项。表中关联仅表示需要核对的范围。", ""]
    for field, title, label in (("checks", "专项验收", "检查目标"), ("families", "契约族", "入口")):
        coverage.extend([f"## {title}", "", f"| 编号 | {label} | 任务 |", "| --- | --- | --- |"])
        for key, value in data[field].items():
            members = ids(int(t["id"][7:]) for t in rows if key in t[field])
            if field == "families":
                value = "、".join(f"[{name}]({design_path(name)})" for name in value)
            elif key.startswith("接入."):
                value = f"[Caors {key[3:]}](../../design/caors-integration.md#接入验收)"
            coverage.append(f"| {key} | {value} | {members} |")
        coverage.append("")
    return {"tasks.md": "\n".join(tasks), "coverage.md": "\n".join(coverage)}


def verify(root, write=False):
    data = json.loads((root / "tasks.json").read_bytes())
    for name, content in render(data).items():
        path = root / name
        if write:
            path.write_bytes(content.encode())
        else:
            require(path.read_text(encoding="utf8") == content, f"{name} 与清单不一致，请运行 --write")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="重新生成两份 Markdown 表格")
    try:
        verify(ROOT, parser.parse_args().write)
    except (OSError, KeyError, TypeError, ValueError) as error:
        parser.error(str(error))
    print("重建任务、验收映射和生成文档一致")
