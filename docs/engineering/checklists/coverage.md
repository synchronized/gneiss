<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

<!-- 由 scripts/docs/verify_tasks.py 从 tasks.json 生成。 -->

# 重建验收映射

[使用说明](reconstruction.md) · [任务清单](tasks.md) · [场景](scenarios.md)

编号只写任务尾号。同一任务可以覆盖多个检查项。表中关联仅表示需要核对的范围。

## 专项验收

| 编号 | 检查目标 | 任务 |
| --- | --- | --- |
| BV01 | Target DAG 与源码 include 分层检查均通过；无循环依赖；Resource Data 不依赖 Function Runtime；Physics 不依赖 Animation；纯 Animation Core 可独立构建。 | 021、430 |
| BV02 | Runtime 不链接 Import/Cook 开发期依赖；Cooker 与 Editor 共享 Scene Resource / Resolver，Cooker 不链接 World 或 Scene Runtime。 | 160、307 |
| BV03 | Client/Server/Web/Editor/Cooker Profile 配置、构建及最小启动；非法 Feature 组合配置失败；Headless 无 GPU/Audio 初始化。 | 022、050、672 |
| BV04 | Native Host/Gameplay DLL 同版本工具链与 Feature 握手；不匹配拒绝；共享 CAORS/Gneiss 状态、类型身份、TLS、分配与销毁；Web 静态注册。 | 023、635 |
| BV05 | Runtime/Pipeline 同进程共享资源定义无重复全局状态；Object Library 的 PIC/导出/链接依赖正确。 | 024、025 |
| BV06 | Physics Query 的安全阶段、Foot IK、Root Motion 权威、Physics-off 动画裁剪；沿用 GP08。 | 396、435、436 |
| GP01 | Headless Application 初始化、关闭、Runtime 所有权 | 050、240、670、679 |
| GP02 | Native/Web IO Completion、取消、Buffer 保活 | 072、073、074、079 |
| GP03 | Asset Single-flight、版本竞争、依赖循环 | 106、107、108、109、113、240 |
| GP04 | EnTT 与 CAORS Plan 合法组件构造 | 233、234、235 |
| GP05 | Scene/Prefab、引用、Override、新架构用户 Schema Migration（GC-A08；不补建旧引擎兼容链） | 302、305、307、309、312 |
| GP06 | Granit 上传、GPU Completion、资源退休 | 354、359、671 |
| GP07 | ECS Access Declaration、DAG、Barrier | 194、195、197、200 |
| GP08 | Physics/Animation Root Motion、姿态权威 | 393、435、436 |
| GP09 | Audio 实时安全、Streaming、设备关闭 | 470、474、476 |
| GP10 | Yoga、Text Shaping、Glyph Atlas | 505、506、508、511 |
| GP11 | Lua Meta Bridge、Dispatcher、Async、GC | 542、546、548、550、551 |
| GP12 | Editor 多文档事务、Schema Export、IPC | 580、583、585、635、638 |
| IV01 | Gneiss 宿主 Input/IME/Clipboard | 500、513 |
| IV02 | Capture/Release | 512 |
| IV03 | 多 World Tick 消费 | 502 |
| UV01 | Yoga Native/Web Measure | 511 |
| UV02 | 派发销毁 | 512 |
| UV03 | 异步实例化关闭竞争 | 515 |
| TV01 | FreeType/HarfBuzz 线程安全 | 505、506 |
| TV02 | Unicode/Web 体积 | 505、672 |
| TV03 | Atlas GPU 退休 | 508、514 |
| SV01 | Lua RAII/Error/Yield | 547 |
| SV02 | 等待终态与恢复资格分离 | 548 |
| SV03 | Reload 发布前失败与旧 Coroutine 退休 | 549 |
| SV04 | Allocator/GC/执行预算 | 541、551 |
| SV05 | Meta Bridge 授权、两阶段安装失败清理、数值转换/引用返回 | 542、543 |
| SV06 | Dispatcher 错误隔离、列表变更、1k/10k/100k 实例及批量性能 | 546、673 |
| EIV01 | 多 Document 候选提交、Undo/Redo、连续编辑取消 | 583、584、587 |
| EIV02 | Schema Export 配对、历史版本迁移、未知字段保留 | 580、581 |
| EIV03 | Play IPC 握手、失效身份、崩溃/退出、独立窗口 | 631、635、638 |
| EIV04 | Prefab Apply/Rebase/Conflict 与 Preview 失败 | 588、589 |
| EIV05 | Undo 内存预算、磁盘保存恢复、Drawer 扩展 | 584、585、586、673 |
| 路线.CI01 | invoke_on 适配与错误路径恢复 | 041 |
| 路线.CI02 | CPU priority、Pump 公平性 | 041、051 |
| 路线.CI03 | Plan 引用扫描与领域 remap | 048、301 |
| 路线.CI04 | Graph Run-local 数据寿命 | 196 |
| 路线.CI05 | Frame Awaitable 由 Gneiss 提供 | 045 |
| 路线.CI06 | EnTT 不可移动 Component 构造 | 234 |
| 路线.CI07 | 历史 Schema Snapshot/版本清单 | 302、581 |
| 路线.CI08 | 核对 GR01 音频目标，旧 AU01–21 原文缺失，不据此推断兼容性 | 001、470 |
| 路线.CI09 | 旧 Meta/Serialization/Async 逐契约覆盖审计 | 004、046 |
| 路线.CI10 | 旧领域 API 示例与历史覆盖段落逐条核对 | 004、006 |
| 路线.CI11 | Granit、Lua、Jolt、ozz、Yoga 等锁定版本与实际 API | 003、027、390、430、511、540 |
| 共享.CI01 | Local、PR、Nightly、Release 为执行等级，不替代 P0/P1 支持等级。 | 028 |
| 共享.CI02 | 风险驱动代表性组合，不做全笛卡尔积；发布覆盖实际声明支持的配置。 | 028、680 |
| 共享.CI03 | Caors PR 候选：Windows MSVC Shared Debug、Static Release；Linux GCC Static Debug、Clang Shared Release；Web Emscripten Static Release。 | 025、672 |
| 共享.CI04 | 扩展矩阵覆盖 clang-cl、补充链接组合、无异常、ASan/UBSan、独立 TSan、压力及安装消费者；不支持组合显式记录。 | 022、672 |
| 共享.CI05 | Granit CPU/Mock 与实际 Backend 编译、执行、图像回归分离；软件 GPU 与物理 GPU 证据分离。 | 022、672 |
| 共享.CI06 | Gneiss Headless 独立门禁，不依赖 GPU SDK/SDL3/ImGui；按能力增加 Asset、Physics、Rendering、Editor。 | 028、670、672 |
| 共享.CI07 | Node 与真实浏览器分别验收；Web 宿主推进、静态注册及部署条件独立记录。 | 028、672、680 |
| 共享.CI08 | No Exceptions 区分编译、合法运行、可恢复错误与预期 fatal 独立进程测试。 | 028、672、680 |
| 共享.CI09 | PR 按实际影响闭包选择测试；公共 ABI、构建模块及依赖变更扩大消费者覆盖；不确定则保守扩大。 | 028、680 |
| 共享.CI10 | 必需测试 skip/not-run 不通过发布门禁；重试保留首次失败，不以重试掩盖不稳定。 | 028、680 |
| 共享.CI11 | 共享 CMake 测试机制；CI 工作流由项目维护，通用可复用 workflow 按实际重复提取，不绑定 Runtime。 | 028、680 |
| 共享.CI12 | 固定 SHA、依赖、工具链、runner、命令、配置及结果；发布测试实际归档消费者，历史证据不自动等于当前通过。 | 028、680 |
| 接入.CI01 | [Caors CI01](../../design/caors-integration.md#接入验收) | 000、001、002、005 |
| 接入.CI02 | [Caors CI02](../../design/caors-integration.md#接入验收) | 024、025 |
| 接入.CI03 | [Caors CI03](../../design/caors-integration.md#接入验收) | 046、047、233 |
| 接入.CI04 | [Caors CI04](../../design/caors-integration.md#接入验收) | 047、048、302 |
| 接入.CI05 | [Caors CI05](../../design/caors-integration.md#接入验收) | 303、304、588 |
| 接入.CI06 | [Caors CI06](../../design/caors-integration.md#接入验收) | 041、043、106、113、240、679 |
| 接入.CI07 | [Caors CI07](../../design/caors-integration.md#接入验收) | 194、271、354 |
| 接入.CI08 | [Caors CI08](../../design/caors-integration.md#接入验收) | 580、583、635 |
| 接入.CI09 | [Caors CI09](../../design/caors-integration.md#接入验收) | 671 |

## 契约族

| 编号 | 入口 | 任务 |
| --- | --- | --- |
| AC/GC/LA/BA/FS/APP | [architecture](../../design/architecture.md) | 006、020、021、022、023、026、040、044、047、049、050、300、302、632、670 |
| GRL/MLA | [repository-layout](../../design/repository-layout.md) | 021、024、029 |
| MG/CDI/CAE | [caors-integration](../../design/caors-integration.md) | 002、004、025、041、046、047、048 |
| EX/OM/CJI | [caors-integration](../../design/caors-integration.md) | 040、041、042、043、044、045、046、051、196、679 |
| MG20 | [reflection](../../design/reflection.md) | 046、047、048 |
| RO/RL | [runtime-lifecycle](../../design/runtime-lifecycle.md) | 040、049、050、239、240、670、679 |
| AS | [runtime-lifecycle](../../design/runtime-lifecycle.md) | 042、043、045、196 |
| WRE | [runtime-lifecycle](../../design/runtime-lifecycle.md) | 231、232、237、240 |
| IOC/IR | [io](../../design/io.md) | 070、071 |
| IBE | [io](../../design/io.md) | 072、073、074、079 |
| VFC/FP | [vfs](../../design/vfs.md) | 075、076、077、078、080 |
| AOM/AES | [asset-manager](../../design/asset-manager.md) | 100、101、102、106、109、110、113、240 |
| ADP/ALR/RG | [asset-manager](../../design/asset-manager.md) | 103、107、108 |
| ASR | [asset-streaming](../../design/asset-streaming.md) | 110、111、112、359、474、477 |
| LAF/PPF | [artifact-format](../../design/artifact-format.md) | 104、105、114、115、155、159、163 |
| APC/SIT/IBC | [asset-pipeline](../../design/asset-pipeline.md) | 150、151、152、153、154、156、157、158、162、306 |
| AF/IP/SI/AD | [asset-pipeline](../../design/asset-pipeline.md)、[artifact-format](../../design/artifact-format.md)、[asset-manager](../../design/asset-manager.md) | 104、105、109、111、115、151、153、161、163 |
| SA/SIP/WR/SV/EV | [ecs-scheduler](../../design/ecs-scheduler.md) | 190、191、192、193 |
| EP/FE/SF/FWE | [ecs-scheduler](../../design/ecs-scheduler.md) | 194、195、196、197、201、238 |
| EA/CB/WT | [ecs-access](../../design/ecs-access.md) | 198、199、200、230、235 |
| RC/CL/CUD | [component-lifecycle](../../design/component-lifecycle.md) | 233、234、235、236、237 |
| CC/ES/GWE | [world](../../design/world.md) | 190、200、230、233、239 |
| GTH | [transform-hierarchy](../../design/transform-hierarchy.md) | 270、271、272、273、274 |
| REF/ADDR/SP/PO | [scene-records](../../design/scene-records.md) | 300、301、302、303、304、305、310、588 |
| SPI/GSE/GC-A02/GC-A08 | [scene-prefab](../../design/scene-prefab.md) | 047、300、302、305、306、307、308、309、310、311、312、592、670 |
| GRI/RND/GWP | [rendering](../../design/rendering.md)、[granit-integration](../../design/granit-integration.md) | 026、027、350、351、352、353、354、355、356、357、358、359、360、361、362、500、637、670、671 |
| GPH/PH/GC-A05 | [physics](../../design/physics.md) | 274、390、391、392、393、394、395、396、397、398、399、400 |
| AN/PH/GR01/AUD | [simulation](../../design/simulation.md)、[animation](../../design/animation.md)、[physics](../../design/physics.md)、[audio](../../design/audio.md) | 393、430、431、432、433、434、435、436、437、438、470、471、472、473、474、475、476、477 |
| IN/UI/TX/GI | [input](../../design/input.md)、[text](../../design/text.md)、[ui](../../design/ui.md) | 500、501、502、503、505、506、507、508、510、511、512、513、514、515、516、517、552 |
| SC | [scripting](../../design/scripting.md) | 540、541、542、543、544、545、546、547、548、549、550、551、552、553 |
| ED/EI | [editor](../../design/editor.md) | 580、581、582、583、584、585、586、587、588、589、590、591、592、635 |
| GER/GC-A07 | [editor-runtime-rpc](../../design/editor-runtime-rpc.md) | 630、631、632、633、638、639、640 |
| RV/A03 | [editor](../../design/editor.md) | 592、634、635、636、637 |
| PRC/F03/SLC | [reconstruction](../../design/reconstruction.md) | 000、001、002、006、677、699 |
| CPB/DEP/CMB/DPM/TGT/PLT/PKG | [platform-build](../../design/platform-build.md) | 002、003、020、022、024、025、027、051、160、670、672、675、676、680 |
| API | [naming](../../design/naming.md) | 029、678 |
| TST/BM/EVD | [scenarios](scenarios.md) | 005、028、673、674、678、680、699 |
