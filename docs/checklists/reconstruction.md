<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 重建验收使用说明

[验收清单](README.md) · [目标设计](../design/README.md) · [任务清单](tasks.md) · [验收映射](coverage.md) · [场景](scenarios.md)

本清单从 Gneiss v0.278 准备材料校订，保留 GNEISS 原编号。215 项必需任务、639 可选、640 后续、699 汇总。
这些条目描述目标，未据此认定实现、验证或发布。具体版本按[版本与验收](../versions/README.md)记录范围及证据。

## 从哪里开始

1. 000 只读核对现场。001 记录可恢复提交、原始素材和许可，按 [PRC](../design/reconstruction.md) 区分保留、隔离与需授权删除的内容。
2. 002 核对 [Caors](../design/caors-integration.md) 和 [Granit](../design/granit-integration.md) 的完整验收、可消费版本和共同依赖。按 F03，交接条件未满足时可做文档审计，正式实施仍受阻。交付顺序不产生额外链接依赖。
3. 003–006 核对第三方、旧接口、基线与任务差异。遗留编号 GMB/GLR 的兼容范围按 PRC 复核。旧 ACO/DM 的接口清单需对照实际调用方复查。
4. 020 建立构建入口，028 建立最小测试与证据入口。之后按前置关系推进。GM00–09 用于分组，同组不要求串行。遇到[现行规则与目标的差异](../design/README.md)，先确认涉及的架构决策。

## 现场核对入口

在 000–002 复查以下实际依赖。按[模块处置](../design/reconstruction.md)保护素材、许可和可复现输入，逐条记录变化。

| 入口 | 当前依赖与复核动作 |
| --- | --- |
| [基础模块](../../engine/CMakeLists.txt) | Base、Math、Core、Meta、Serialization、Events、Async、Logging 分别装配。先核对类型身份、序列化格式、事件和任务寿命。保留 [Caors 派生代码许可](../../3rd/caors-core-values-LICENSE)。 |
| [资源](../../engine/src/resource/CMakeLists.txt) 与 [文件](../../engine/src/function/files/CMakeLists.txt) | 资源消费本地序列化，文件访问消费 Tasks 和 IO。隔离旧运行时，保留输入样本及取消、排空反例。 |
| [宿主窗口](../../engine/src/platform/window/CMakeLists.txt) 与 [Engine](../../engine/CMakeLists.txt) | 窗口依赖 granit::window，Engine 直接链接渲染管线。复核宿主与呈现分工，单独验证无设备路径。 |
| [工具链](../../tooling/CMakeLists.txt) | Tooling 公开链接 Engine。分别核对 glTF、切线、纹理编码和 PNG 输入输出，限定可复用算法。 |
| [项目配置](../../project/CMakeLists.txt)、[编辑器](../../editor/CMakeLists.txt) 和 [运行宿主](../../runtime/CMakeLists.txt) | 三者均消费 Engine。复核离线文档读取、进程间协议、Play 关闭与作者数据隔离。 |

## 独立核验 Caors

[候选版本与摘要](../../cmake/testing/fixtures/caors_consumer/caors_pin.cmake)仅供独立消费者使用。
从 [Caors 发布页](https://github.com/synchronized/caors-core/releases)取得对应源码制品，先校验摘要，再从该归档构建并安装到空前缀。
在仓库根目录执行以下 PowerShell 命令，环境变量分别指定归档文件和安装前缀。切换安装包时使用新构建目录。

```powershell
$fixture = "cmake/testing/fixtures/caors_consumer"
cmake "-Darchive=$env:CAORS_ARCHIVE" -P "$fixture/caors_pin.cmake"
cmake -S $fixture -B build/check-caors "-Dcaors_DIR=$env:CAORS_PREFIX/lib/cmake/caors" -DCMAKE_BUILD_TYPE=Release
cmake --build build/check-caors --config Release
ctest --test-dir build/check-caors -C Release --output-on-failure
```

逐步检查退出码。核对实际解析的 caors_DIR 与安装来源。检查头库版本一致、同代计划查找成功和跨代拒绝。
正式交接还要比对 [Granit 固定提交](../../cmake/dependencies/granit_version.cmake) 的依赖与最终链接，验证同进程只有一份运行时。仅通过独立测试不能关闭 002。

## 怎样判断任务可以验收

- 技术前置（requires）表示消费关系。证据（evidence）表示验收时必须具备的其他结果。两类边合并后须无环。例如 021 和 630 的验收依赖 028，运行时不需要链接测试组件。
- 先读任务范围和排除项，再查契约族及专项检查。接入.CI 指 Caors 消费，路线.CI 指实施风险，共享.CI 指跨项目构建验证。调度.SV 指服务访问，SV01–06 指脚本测试。资产.RG 指强保活图。
- 用 [GM 场景](scenarios.md)注入失败。240 检查双 World 共享加载与单方退出，关联 GP01、GP03。679 按 RL 和 EX 检查最后一次回调与执行器释放。GP08 单独检查物理和动画的姿态权威。
- 670 需在无窗口和 GPU SDK 的独立环境运行，671 另验真实渲染。检查任务图只能排除已知的错误依赖，实际构建还须检查 CMake、包含关系与最终链接。
- 680 在同一候选提交上核对其余 214 项必需任务，含性能及许可。变更后按影响重新验证，复用证据须注明原提交、配置和适用范围。699 复核候选及版本范围。必需证据缺失、跳过或受阻时不能通过。若版本明确纳入可选项，须另外提供对应证据。

## 维护与检查

编辑 [tasks.json](tasks.json) 中的任务、契约族和检查项。任务表及反向索引由同一份数据生成。增删稳定编号或调整阶段时同步复核校验器里的范围和反例。
在仓库根目录使用 Python 3.10 或更高版本执行以下命令。首行仅在更新清单后执行。

```sh
python scripts/docs/verify_tasks.py --write
python scripts/docs/verify_tasks.py
python -B -m unittest discover -s scripts/docs
```

校验器检查编号、阶段、引用、契约族前缀、依赖闭包及生成文件一致性。契约具体条文、调用路径与平台实测仍需人工复核。
