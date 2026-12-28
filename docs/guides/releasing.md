<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# PR 检查与源码发布

[验收工作流](../../.github/workflows/verify.yml)只接受手动调度，权限为读取仓库。Push、PR、合并、Tag 和 Release 都不自动启动矩阵。远端操作须有对应授权。下列命令使用 Bash、Python 3.11+、Git 和已登录的 GitHub CLI。

## 选择检查

先查相同 SHA 的运行、已通过的检查及失败原因。按整个 PR 累计差异选择覆盖范围，多个领域重叠时选更大的范围。
所有档位都检查共享规范、文档任务和发布脚本。升级共享规范时同步核实工作流中的工具提交。

| scope | 适用变更与附加验证 |
| --- | --- |
| docs | 仅文档、工程规范 |
| asset | Linux GCC 静态，运行 Asset、Scene、Cook 及命令行用例 |
| world | Linux GCC 静态，运行 World、ECS、Scene、Application 和无窗口用例 |
| native | 单平台原生回归，Linux GCC 静态构建与全部默认测试 |
| web | Emscripten、Node 和真实浏览器读取 |
| full | 公共接口、安装、依赖、跨平台、高风险变更及发布。Linux GCC/Clang、Windows MSVC/Clang 分别测试静态和共享 Caors，验证安装消费及父工程。共享组合启用原生 IO、音频设备和 Deflate。另跑 Linux Clang ASan/UBSan 与 Web |

[验证工作流](../../.github/workflows/verify.yml)按提交固定 caors-ci v0.1.1，选择 GCC 14、Linux LLVM 19 和 MSVC 14.41，缺失时允许安装。源码归档复验也使用 GCC 14。可在运行摘要中核对实际版本、来源和路径。Windows Clang 保留 `clang/clang++` 驱动，Web 继续核验 emsdk 的固定提交。

本矩阵面向当前无窗口工程。发布前仍须复核[适用验收条件](../engineering/checklists/reconstruction.md)，逐项补足平台、硬件、性能、许可和人工验收证据。不得用一个绿色运行替代尚未执行的专项验证。

首次接入时，GitHub 要求[默认分支先包含手动工作流](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/manually-run-a-workflow)。若 main 尚无此文件，先单独评审并接入工作流入口，更新候选后再验收。不能先行接入时，按项目规则完成合并前必需检查，采用合并后验收。旧工作流的结果不能代替新矩阵。

## 冻结候选

核实 origin 指向 synchronized/gneiss，完成版本号、变更日志和说明。检查目标分支保护、审批、必需状态及快进权限。允许快进才选候选分支。若需合并提交、Squash、Rebase 或保护规则不允许直接更新，先按仓库规则合并，再以 main 为 branch。普通 PR 不填版本，正式准备发布时尽量将高风险 PR 完整检查与候选验收合并为一次。

```bash
set -euo pipefail
repo=synchronized/gneiss
branch=release/candidate  # 改为实际分支
tag=v1.2.3                # 改为实际版本
git fetch origin "refs/heads/$branch"
sha=$(git rev-parse FETCH_HEAD)
gh run list -R "$repo" --commit "$sha"
# 确认没有可复用的运行后执行
gh workflow run verify.yml -R "$repo" --ref "$branch" -f scope=full -f version="$tag"
```

核对运行页面的完整 SHA、来源分支和所有必需作业。冻结后不提交验收记录。相同提交只重试失败作业，缺席、取消和跳过的必需检查均须补齐。SHA 改变后重新冻结并完整验收。不可用 PR 临时合并提交或仅文件树相同的运行替代。
从成功运行的 source 作业摘要取得 **SHA256SUMS 文件本身的 SHA-256**，连同运行编号、配置和专项结果留在 PR。不要从下载文件重新推导可信值。

```bash
run=123456  # 改为成功运行的编号
trusted=填写验收记录的64位摘要
python scripts/release.py preflight "$tag" "$sha" "$run" --trusted "$trusted"
```

## 快进与打标签

执行前重新检查 PR 审批、保护规则、候选头及标签可用性。以下非强制推送仅用于获准快进的候选分支。它直接推进远端 main，不改本地工作树。若失败，停止该路径。不得使用 force 或绕过保护。改用正常合并时回到上一节，针对实际合并 SHA 验收。合并后验收路径跳过本段快进命令。

```bash
git fetch origin "refs/heads/main"
git merge-base --is-ancestor FETCH_HEAD "$sha"
test "$(git ls-remote origin "refs/heads/$branch" | cut -f1)" = "$sha"
git push origin "$sha:refs/heads/main"
```

两条路径都须在打标签前确认远端 main 仍是已验收的 SHA。若已变化，停止并重新评估候选。确认远端没有同名标签及发布，且已获发布授权后继续。

```bash
test "$(git ls-remote origin refs/heads/main | cut -f1)" = "$sha"
existing=$(git ls-remote origin "refs/tags/$tag")
test -z "$existing"
git tag -a "$tag" "$sha" -m "$tag"
git push origin "refs/tags/$tag"
python scripts/release.py publish "$tag" "$sha" "$run" --trusted "$trusted" --notes release-notes.md
```

## 制品与恢复

[发布工具](../../scripts/release.py)使用冻结提交与固定子模块对象生成源码包，包含 EnTT、miniaudio 和 miniz。Caors 等构建依赖仍按[构建指南](building.md)获取。source 作业从包内源码构建并运行无窗口宿主，上传源码包、manifest.json 和 SHA256SUMS，申请保留 30 天。发布附件与 GitHub 自动生成的源码归档分开核对。

publish 重新下载指定运行的同一批制品，核对运行、摘要、附件集合、版本、提交、远端 main 和解引用后的标签，拒绝已有同名发布或草稿。上传后重新下载全部附件复核。缺失、过期、来源不明或校验失败时暂停发布，替换制品须重新验收。不得静默重打包。

网络中断后先查询远端标签、Release 及草稿。已有公开发布可单独下载复核，保留原始运行编号和可信摘要。历史复核允许 main 已推进。部分上传或下载不一致时记录差异，按发布授权单独处理，禁止覆盖重传。

```bash
gh release view "$tag" -R "$repo"
python scripts/release.py audit "$tag" "$sha" "$run" --trusted "$trusted"
```
