# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""核对同一构建的零帧与双帧 Tracy 捕获。"""

import argparse
import csv
import io
import re
import subprocess
from collections import Counter
from pathlib import Path


def inspect(path, exporter, detailed, frames):
    summary = path.with_suffix(".log").read_text(encoding="utf-8", errors="replace")
    markers = re.findall(r"^Frames:\s*(\d+)\s*$", summary, re.MULTILINE)
    if len(markers) != 1:
        raise SystemExit(f"{path} 的捕获日志缺少唯一帧数")
    raw = subprocess.check_output([exporter, str(path)])
    counts = Counter()
    for row in csv.DictReader(io.StringIO(raw.decode("utf-8", errors="replace"))):
        counts[row["name"]] += int(row["counts"])
    expected = {
        "runtime.update": frames,
        "runtime.stop": 1,
        "world.fixed_step": 2 * frames,
        "ecs.schedule": 4 * frames,
        "ecs.commit": 4 * frames,
        "ecs.update": frames if detailed else 0,
    }
    for name in ("io.memory.read", "asset.start", "asset.decode", "asset.publish", "asset.deliver"):
        expected[name] = int(frames > 0)
    for name, value in expected.items():
        if counts[name] != value:
            raise SystemExit(f"{path} 的 {name} 次数应为 {value}，实际 {counts[name]}")
    if counts["runtime.poll"] < 17:
        raise SystemExit(f"{path} 缺少额外轮询")
    return int(markers[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("poll", type=Path, help="仅轮询的 .tracy 文件，旁边保留同名 .log")
    parser.add_argument("capture", type=Path, help="双帧 .tracy 文件，旁边保留同名 .log")
    parser.add_argument("--exporter", default="tracy-csvexport")
    parser.add_argument("--detailed", action="store_true")
    args = parser.parse_args()
    idle = inspect(args.poll, args.exporter, args.detailed, 0)
    active = inspect(args.capture, args.exporter, args.detailed, 2)
    if active - idle != 2:
        raise SystemExit(f"主帧增量应为 2，实际 {active - idle}")
    print(f"帧计数 {idle} → {active}，同步区间次数符合预期")


if __name__ == "__main__":
    main()
