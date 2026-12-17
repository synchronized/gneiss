# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors
"""生成、核对和发布同一批源码附件。只有 publish 子命令写入远端。"""

import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import subprocess
import tarfile
import tempfile

REPO = "synchronized/gneiss"
MANIFEST = "manifest.json"
SUMS = "SHA256SUMS"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def output(*args):
    return subprocess.check_output(args, text=True, encoding="utf-8").strip()


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def identity(tag, sha, run):
    require(re.fullmatch(r"v\d+\.\d+\.\d+(?:-[A-Za-z0-9]+(?:[.-][A-Za-z0-9]+)*)?", tag), "版本标签无效")
    require(re.fullmatch("[0-9a-f]{40}", sha), "需要完整提交 SHA")
    require(re.fullmatch("[1-9][0-9]*", run), "运行编号无效")
    return dict(tag=tag, commit=sha, run=run, repository=REPO,
                source=f"gneiss-{tag}-source.tar.gz")


def create(directory, info):
    sha = info["commit"]
    require(output("git", "rev-parse", "HEAD") == sha, "检出提交与冻结提交不符")
    directory.mkdir(parents=True, exist_ok=False)
    modules = {}
    for line in output("git", "ls-tree", "-r", sha).splitlines():
        if line.startswith("160000 "):
            meta, name = line.split("\t", 1)
            pin = meta.split()[-1]
            require(output("git", "-C", name, "rev-parse", "HEAD") == pin, f"子模块不符 {name}")
            modules[name] = pin
    # 只归档 Git 对象，忽略工作区修改、缓存和未跟踪文件。
    source = directory / info["source"]
    with tarfile.open(source, "w:gz") as dest:
        for name, commit in [(".", sha), *modules.items()]:
            prefix = "gneiss/" if name == "." else f"gneiss/{name}/"
            data = subprocess.check_output(["git", "-C", name, "archive", "--format=tar",
                                            f"--prefix={prefix}", commit])
            with tarfile.open(fileobj=io.BytesIO(data)) as src:
                for item in src:
                    dest.addfile(item, src.extractfile(item) if item.isfile() else None)
    manifest = dict(info, submodules=modules, size=source.stat().st_size, sha256=digest(source))
    (directory / MANIFEST).write_bytes((json.dumps(manifest, indent=2) + "\n").encode())
    checks = "".join(f"{digest(p)}  {p.name}\n" for p in (source, directory / MANIFEST))
    (directory / SUMS).write_bytes(checks.encode())
    return digest(directory / SUMS)


def verify(directory, info, trusted):
    names = [info["source"], MANIFEST, SUMS]
    require(sorted(p.name for p in directory.iterdir()) == sorted(names), "附件集合不符")
    files = [directory / name for name in names]
    require(all(p.is_file() and not p.is_symlink() for p in files), "附件必须为普通文件")
    source, manifest, sums = files
    require(digest(sums) == trusted, "校验清单与验收记录不符")
    checks = "".join(f"{digest(p)}  {p.name}\n" for p in (source, manifest))
    require(sums.read_bytes() == checks.encode(), "附件 SHA-256 不符")
    data = json.loads(manifest.read_bytes())
    require(all(data.get(k) == v for k, v in info.items()), "候选身份不符")
    require(data["sha256"] == digest(source) and data["size"] == source.stat().st_size,
            "源码包与清单不符")
    return files


def check_run(info):
    run = json.loads(output("gh", "api", f"repos/{REPO}/actions/runs/{info['run']}"))
    require(run["path"] == ".github/workflows/verify.yml" and run["event"] == "workflow_dispatch"
            and run["head_sha"] == info["commit"] and run["conclusion"] == "success"
            and run["status"] == "completed", "验收运行不匹配或尚未成功")


def check_refs(info, *, require_main=True):
    tag = "refs/tags/" + info["tag"]
    refs = output("git", "ls-remote", f"https://github.com/{REPO}.git",
                  "refs/heads/main", tag, tag + "^{}")
    remote = {ref: sha for sha, ref in (line.split() for line in refs.splitlines())}
    require(remote.get(tag + "^{}", remote.get(tag)) == info["commit"], "远端标签与候选不一致")
    if require_main:
        require(remote.get("refs/heads/main") == info["commit"], "远端 main 与候选不一致")


def deliver(action, info, trusted, notes):
    check_run(info)
    tag = info["tag"]
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp) / "candidate"
        if action != "audit":
            subprocess.run(["gh", "run", "download", info["run"], "-R", REPO, "-n",
                            f"source-{tag}-{info['commit']}", "-D", folder], check=True)
            files = verify(folder, info, trusted)
            if action == "preflight":
                return
            require(notes and notes.is_file(), "缺少发布说明")
            tags = output("gh", "api", "--paginate", f"repos/{REPO}/releases?per_page=100",
                          "--jq", ".[].tag_name").splitlines()
            require(tag not in tags, "已有同名发布或草稿，请先核对远端")
            check_refs(info)
            # 不覆盖已有 Release。失败后先核对远端，再单独执行 audit。
            cmd = ["gh", "release", "create", tag, "-R", REPO, "--verify-tag",
                   "--notes-file", notes, "--title", tag]
            if "-" in tag:
                cmd.append("--prerelease")
            subprocess.run([*cmd, *files], check=True)
        check_refs(info, require_main=False)
        downloaded = Path(tmp) / "published"
        subprocess.run(["gh", "release", "download", tag, "-R", REPO, "-D", downloaded], check=True)
        verify(downloaded, info, trusted)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["create", "verify", "preflight", "publish", "audit"])
    parser.add_argument("tag")
    parser.add_argument("sha")
    parser.add_argument("run")
    parser.add_argument("--directory", type=Path, default=Path("build/release"))
    parser.add_argument("--trusted")
    parser.add_argument("--notes", type=Path)
    args = parser.parse_args()
    info = identity(args.tag, args.sha, args.run)
    trusted = args.trusted
    if args.action == "create":
        trusted = create(args.directory, info)
    require(trusted, "请从验收运行记录取得 SHA256SUMS 的可信摘要")
    if args.action in ("create", "verify"):
        verify(args.directory, info, trusted)
    else:
        deliver(args.action, info, trusted, args.notes)
    print(f"{args.action} OK {args.sha} SHA256SUMS {trusted}")


if __name__ == "__main__":
    main()
