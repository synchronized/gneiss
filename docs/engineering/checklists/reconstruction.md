<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 重建验收使用说明

[验收清单](README.md) · [目标设计](../../design/README.md) · [任务清单](tasks.md) · [验收映射](coverage.md) · [场景](scenarios.md)

本清单从 Gneiss v0.278 准备材料校订，保留 GNEISS 原编号。215 项必需任务、639 可选、640 后续、699 汇总。
这些条目描述目标，未据此认定实现、验证或发布。在对应 PR 记录范围及证据。

## 从哪里开始

1. 000 只读核对现场。001 记录可恢复提交、原始素材和许可，按 [PRC](../../design/reconstruction.md) 区分保留、隔离与需授权删除的内容。
2. 002 核对 [Caors](../../design/caors-integration.md) 和 [Granit](../../design/granit-integration.md) 的完整验收、可消费版本和共同依赖。按 F03，交接条件未满足时可做文档审计，依赖联合交付的实施仍受阻，独立范围见下文。交付顺序不产生额外链接依赖。
3. 003–006 核对第三方、旧接口、基线与任务差异。遗留编号 GMB/GLR 的兼容范围按 PRC 复核。旧 ACO/DM 的接口清单需对照实际调用方复查。
4. 020 建立构建入口，028 建立最小测试与证据入口。之后按前置关系推进。GM00–09 用于分组，同组不要求串行。遇到[现行规则与目标的差异](../../design/README.md)，先确认涉及的架构决策。

## 独立核验 Caors

[候选版本与摘要](../../../cmake/dependencies/caors_pin.cmake)由根工程和独立消费者共用。
从 [Caors 发布页](https://github.com/synchronized/caors-core/releases)取得对应源码制品，先校验摘要，再从该归档构建并安装到空前缀。
在仓库根目录执行以下 PowerShell 命令，环境变量分别指定归档文件和安装前缀。切换安装包时使用新构建目录。

```powershell
$fixture = "cmake/testing/fixtures/caors_consumer"
cmake "-Darchive=$env:CAORS_ARCHIVE" -P "cmake/dependencies/caors_pin.cmake"
cmake -S $fixture -B build/check-caors "-Dcaors_DIR=$env:CAORS_PREFIX/lib/cmake/caors" "-DCaorsBuild_DIR=$env:CAORS_PREFIX/lib/cmake/CaorsBuild" -DCMAKE_BUILD_TYPE=Release
cmake --build build/check-caors --config Release
ctest --test-dir build/check-caors -C Release --output-on-failure
```

逐步检查退出码。核对实际解析的 caors_DIR 与安装来源。检查头库版本一致、同代计划查找成功和跨代拒绝。

也可从[独立源码构建](../../guides/building.md#依赖与运行库)安装上游包，再由独立宿主验证。
以下示例假设 `build/foundation` 已用 `CAORS_LIBRARY_TYPE=SHARED` 构建 Release，使用默认安装子目录。

```powershell
$prefix = "$PWD/build/caors-sdk"
cmake --install build/foundation --config Release --prefix $prefix
$hostFixture = "cmake/testing/fixtures/caors_host"
cmake -S $hostFixture -B build/host-package "-DCaorsBuild_DIR=$prefix/lib/cmake/CaorsBuild" "-Dcaors_DIR=$prefix/lib/cmake/caors" -DCAORS_BUILD_OFFLINE=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/host-package --config Release
ctest --test-dir build/host-package -C Release --output-on-failure --no-tests=error
cmake -S $hostFixture -B build/host-source "-DCaorsBuild_DIR=$prefix/lib/cmake/CaorsBuild" "-DCACHE_ROOT=$PWD/vendor/cache" -DCAORS_LIBRARY_TYPE=SHARED -DCMAKE_BUILD_TYPE=Release
cmake --build build/host-source --config Release
ctest --test-dir build/host-source -C Release --output-on-failure --no-tests=error
```

源码宿主使用离线策略和无效下载地址，缓存必须预填。追加 `-DDEFER_CORE=ON` 可验证父工程只声明来源、
子工程首次引入的情况。动态宿主检查插件与宿主的默认内存资源地址相同；静态配置只检查单体运行。
独立构建保留上游 CAORS 安装规则。[安装验收](../../guides/building.md#安装与独立消费)另查 Gneiss 原生头、领域目标与默认装配。
验证静态和共享 Caors 安装前缀各自可以重定位，互换 `caors_DIR` 时配置拒绝不匹配的运行库。
正式交接还要比对接入时选定的 Granit 提交及其依赖与最终链接，验证同进程只有一份运行时。仅通过独立测试不能关闭 002。

## Granit 交付前可独立验证的范围

本轮先推进只依赖 Caors 与标准库的工作。保留原图的完整验收前置，单独记录已经验证的子项。
在上一节同一安装环境下运行[无图形依赖的父工程](../../../tests/integration/caors/CMakeLists.txt)。

```powershell
cmake -S tests/integration/caors -B build/check-foundation "-Dcaors_DIR=$env:CAORS_PREFIX/lib/cmake/caors" "-DCaorsBuild_DIR=$env:CAORS_PREFIX/lib/cmake/CaorsBuild" -DCMAKE_BUILD_TYPE=Release
cmake --build build/check-foundation --config Release
ctest --test-dir build/check-foundation -C Release --output-on-failure
```

| 任务 | 本入口可验证 | 完整验收仍需 |
| --- | --- | --- |
| 020、028 | 父子工程复用同一份独立 CaorsBuild 和同一份 core。检查兼容版本、离线缺包和宿主插件运行库身份 | 实际产品配置、安装传播及平台矩阵 |
| 040、041、050 | 从根工程运行[宿主](../../../runtime/app/headless/main.cpp)和[生命周期测试](../../../tests/engine/application/application.cpp)，核对启动中止、注册失败和异常回滚、来源析构时重入停止、Game 队列与数据域续体席位耗尽、帧前停止、停帧排空。原生后台模式另查双 World 作业、独立解码和关闭竞争 | 长时间负载、其他平台、真实服务集成 |
| 042、043、049 | [双 World 关闭用例](../../../tests/engine/scene/world_shutdown.cpp)验证非 Web 平台的父域关闭与提交竞争、父域取消后拒绝接纳、排队任务撤销、满队列重试、共享等待者独立取消及无新帧排空 | 真实加载器、外部服务退休及跨线程 World 请求入口 |
| 044、045 | [固定步时钟](../../../engine/include/gneiss/function/world/simulation_clock.h)按 World 分开计数，验证不同步长和非法配置拒绝、帧间隔裁剪、缩放、暂停、余量和积压。帧、固定步及模拟时间等待分别唤醒，单独 poll 不推进时间 | World 更新、输入消费与关闭时序 |
| 046 | [场景记录用例](../../../cmake/testing/fixtures/caors_consumer/scene_record.cpp)核对候选失败、跨代拒绝和旧操作保活。用[项目 Loader](../../../tests/engine/asset/assets.cpp)检查扩展类型加载与错误操作表拒绝，用[场景用例](../../../tests/engine/scene/scene_instance.cpp)核对持久化描述快照复用 | 可卸载模块代码寿命、并发回调审计 |
| 047、048 | [场景根](../../../engine/src/resource/scene/scene_record.cpp)的 JSON 和 MessagePack 往返、必填字段拒绝、缺失与空引用区分、未解析引用定位、扫描预算 | 真实作者文档、未知字段保留、容器失效和资产解析 |
| 100 | [类型化资产引用](../../../engine/include/gneiss/infrastructure/asset/ref.h)由场景计划绑定，核对 GUID、引用域与目标类型。通过 VFS 加载 MessagePack，核对缺失文件、超限和格式错误 | 网格与纹理的 CPU 产物另见 161，渲染绑定单独验收 |
| 101、102 | [资产测试](../../../tests/engine/asset/assets.cpp)核对独立需求和副本、跨线程释放、驱逐后预算、失败保留旧版本、删除重建与关闭后快照寿命 | 动态内存计费、实际依赖版本和有销毁线程要求的载荷 |
| 103 | [Loader 目录](../../../engine/include/gneiss/infrastructure/reflection/asset_loaders.h)从冻结后的类型能力和同代计划派生，拒绝缺失、重复、跨代及错误类型。用 046 的项目 Loader 检查扩展类型 | 可卸载模块的代码寿命另验 |
| 104 | [Loose 读取](../../../engine/src/infrastructure/asset/artifact.cpp)使用独立编码的样本，覆盖截断、重叠、长度溢出、未知版本、目标不符、填充变化及三种摘要损坏 | 第 3 版另测前缀、块偏移和按块校验 |
| 105 | [索引安装](../../../engine/src/infrastructure/asset/index.cpp)验证整表摘要、重复键、末项版本冲突、缺项删除、坏产物保留旧快照及后续恢复 | 可信摘要由上层提供，单包与多包切换见 114、115 |
| 106 | 不同变体独立加载，同一版本三个等待者共享同一对象且只打开一次，取消一个不影响其他等待者。延迟旧结果至新版发布之后，再核对固定版本交付与当前版本 | 依赖内容影响派生结果时的共享判定 |
| 107 | [资产测试](../../../tests/engine/asset/assets.cpp)覆盖 GNLA 第 2 版依赖表、逻辑互引、跨阶段互等、可选自环、同条目不同操作、关闭时撤销等待和释放需求 | 仅静态声明，未接入 Loader 动态请求及清单固定会话 |
| 108 | [发布检查](../../../engine/src/infrastructure/asset/manager.cpp)拒绝 Live 环和混合环，保留原版本。保留旧快照后跨线程释放，核对需求和预算。不同版本的 Pinned 链按实际寿命释放 | 逐个发布，尚无批量候选切换及后端资源 |
| 109 | 过期结果交付原等待者，新目标失败时保留旧版本、发布序号与诊断，成功重试后清除错误 | 仅控制域单资产发布 |
| 110 | 读取前拒绝超预算换版，最后需求跨线程释放与驱逐竞争，重建条目后尝试号不复用。用[场景实例测试](../../../tests/engine/scene/scene_instance.cpp)核对驱逐后快照保活和卸载后预算归还 | 文档按编码字节数追加计费，不能据此推算实际堆内存峰值 |
| 111 | [块服务](../../../engine/src/infrastructure/asset/chunks.cpp)与场景加载共享同一读取。两个 World 独立取消，验证缓存命中、切片越界及清理后最后释放 | 流式版本按块号区分缓存，不跨未验证来源共享 |
| 112 | 版本和块分别预留输出，切片占满预算时换版在 IO 前失败，释放后重试恢复 | 仅 CPU 固定值和块上界，不含动态解码工作集与 GPU |
| 113 | 项目停止后旧句柄拒绝快照，宿主销毁后在其他线程释放 CPU 快照和句柄，核对注册代最终释放 | 不含后端资源 |
| 114 | [包读取与切换用例](../../../tests/engine/asset/assets.cpp)核对并发开包取消、可信摘要、注册表关联、身份、截断、越界、重叠与损坏载荷 | [多包测试](../../../tests/tools/asset/cook.cpp)覆盖缺包、混代、重复键、跨包依赖、切换与回收 |
| 115 | 切换前固定包区间，验证旧等待者交付、新版损坏不回退、删除遮蔽及未解析依赖跨代失败后重试 | 全量表切换，不支持跨包叠加或历史清单重开 |

[ECS 集成测试](../../../tests/engine/scene/ecs.cpp)覆盖 190–201、230 的运行时路径。
核对跨 World 和代次回绕、组件移除后重装、授权借用过期、固定步与更新、串并行事件顺序、
空查询和失败分片排空。层级用例核对循环、跨场景迁移、奇异矩阵和剪切拒绝。
231–239 复核[跨线程提交](../../reference/world.md#跨线程提交与资产写回)、满队列、提交与关闭竞争、
播放时重入、取出后关闭、候选取消、混合事务过期回滚、跨注册代描述拒绝。
[双 World 资产用例](../../../tests/engine/asset/assets.cpp)复核 237、240 的共享生产者、
单方退出、重试、组件重建和资产槽逻辑引用采集。
[组件生命周期用例](../../../tests/engine/scene/ecs.cpp)覆盖不同描述与运行类型共用计划、
不可移动组件原位构造、保留运行状态、准备失败、部分激活逆序补偿、关闭释放及故障丢弃未发布事件。
该用例使用可隔离的模拟注册，实际外部服务仍需逐一证明其隔离和补偿条件。

[场景实例测试](../../../tests/engine/scene/scene_instance.cpp)覆盖 300、301、308–310 的部分运行时路径。
检查多根 Scene、单根 Prefab、层级环、组件唯一性、重复嵌套地址、描述往返、同步提交、异步加载、
父子位移合成、非法旋转回滚、取消、迁出成员保留及双实例卸载。输入是[已展开对象图](../../reference/scene.md#scene-与-prefab-实例化)。
另验收外部模板环、Variant 属性重放、作用域内互指、外层重绑定、子树删除与非破坏性替换。
311 用同一实例连续提交两次异步替换，核对只有一次提交成功。分别注入依赖缺失、取消、访问者未退出和旧实例独立卸载，
检查失败不移除仍有效的旧实例，迟到的替换不会新增实例。另验替换峰值超预算时旧实例仍可运行。
[构建测试](../../../tests/tools/asset/cook.cpp)用独立注册代构建两种编码的包，再从应用实例化。
[作者文档](../../reference/scene.md#作者文档与-schema-迁移)检查两种自描述编码往返、历史 Schema、
字段改名与删除、继承覆盖重放、整批模板失败隔离及迁移后的运行实例。
同一场景实例测试还检查重挂失败回滚、操作依赖往返、重复 ID、独立重放与幂等结果，
以及组件经项目 AssetManager 异步取得资源、缺失依赖拒绝、World 任务接纳、停止和排空后析构。
构建测试另检查 JSON 文件暂存后恢复、旧字节不匹配、外部编辑与损坏日志保护。
仍需分别验收扩展覆盖操作、未接入接纳机制的领域任务、跨文件一致性及
[替换可见性](../../design/scene-prefab.md)中的更新、输入和提取时序。

[音频资产测试](../../../tests/tools/asset/cook.cpp)覆盖 16/24 位 PCM、无效 WAV、跨块短读、
共享缓存、换包后旧版本读取及关闭后切片保活。启用 [离线混音](../../reference/cooking.md#离线播放与混音)
时追加两路独立播放、跳转、跨环续填、欠载、暂停、循环、停止范围和代次复用检查。
[总线与空间音频](../../reference/cooking.md#路由渐变和空间音频)覆盖路由环拒绝、父级静音、按帧渐变、
24/44.1 kHz 到 48 kHz 的样本与游标、World 监听隔离、声像、距离和多普勒。
对照 [GR01](../../design/audio.md) 和 [ASR31–34](../../design/asset-streaming.md)，启用[设备选项](../../reference/cooking.md#可选的原生音频设备)后还覆盖
有界队列满时停止、空设备回调并发、结束标记、反复启停和宿主关闭。
Deflate 属于容器压缩，未验收每路独立音频解码器、硬件延迟、所有平台的设备静默或 Web 解锁。

### 离线资产构建

| 任务 | 已覆盖的仓内路径 | 尚未覆盖 |
| --- | --- | --- |
| 150、151 | [构建图与设置](../../../tests/tools/asset/cook.cpp)验证缺端口、错类型、环、共享消费拒绝、同计划多次运行、显式目标和编码 | 同步单输出阶段，无并行和插件注册 |
| 152–154 | [命令行测试](../../../tests/tools/asset/assetc.cmake)覆盖移动改名和冲突，库测试核对稳定键、墓碑、替换前后恢复及外部修改保护 | 单写者单文件，不含 Prefab 组件或跨文件事务 |
| 155–159 | 两个场景经真实 Loader 从 Loose 和包加载，检查依赖闭包、输入重排、缓存复用、损坏拒绝、取消与已有输出保护。分包时混入 Loose 或其他代的注册表，破坏包头或修改声明长度，均须拒绝 | 支持分包和进程内缓存，未提供持久 CAS |
| 160 | [外部消费者](../../../cmake/testing/fixtures/asset_tools_consumer/CMakeLists.txt)单独链接工具库并运行，检查工具与运行时目标依赖 | 仓内消费，不验证安装包 |
| 161（部分） | [混合包测试](../../../tests/tools/asset/cook.cpp)验证场景固定物理材质版本、拒绝错类型和越界参数、换版后旧快照可用 | 另测 OBJ 三角形、PPM 奇数尺寸 mip、旧快照换包后按需读取和损坏隔离。渲染材质及后端绑定未覆盖 |
| 162 | 保留历史产物时仅回收无人引用的内存缓存 | 磁盘回收和跨进程租约 |
| 163 | 可选 Deflate 读写回环，核对物理摘要变化、逻辑摘要不变、损坏和超预算拒绝及最终释放 | 覆盖多块网格的独立解压，尚无块内增量解压 |


## 文件与读取的复核范围

按[构建指南](../../reference/io.md#文件读取与挂载)分别运行默认、原生和浏览器专项。[IO 与 VFS 契约检查](io-vfs.md)列出覆盖范围。原生扩展需要显式启用，浏览器检查不计入桌面 CTest。

| 任务 | 入口与检查 | 限制 |
| --- | --- | --- |
| 070、071 | [读取测试](../../../tests/engine/io/io.cpp)覆盖切片、预算、越界、底层短读、提前 EOF、未知大小和关闭后启动 | 未提供内存映射、流式解压 |
| 072、077、079 | [原生目录测试](../../../tests/engine/io/native_io.cpp)覆盖按需读取、文件截断、并发卸载、在途停止和循环排空 | 可信目录，描述符复用通过故障测试模拟，原生平台分别验收 |
| 073、074、078 | [浏览器测试](../../../tests/engine/io/browser_io.cpp)验证真实 Fetch 的接收上限、状态码、版本、取消及释放 | 通过 Application 加载场景并在途中停止，覆盖 051 无窗口推进，同源夹具不覆盖发布部署 |
| 075、076、080 | [挂载实现](../../../engine/src/infrastructure/vfs/vfs.cpp)按段匹配，打开时捕获快照。验证重复键、回退、旧句柄和子区间 | 支持异步内部索引及未压缩区间，压缩与资产语义另行处理 |

[World 运行时](../../../engine/include/gneiss/function/world/world.h)由宿主在 Game 域驱动。暂停只停止模拟时间。停止后禁止新工作，宿主继续推进执行器直到任务域排空。完成结果仍需在实际写回时校验所属 World、实体和请求版本。实际服务接入和版本交付按原任务复核。

## 无设备纵向验证（670）

分别核对[宿主](../../../runtime/app/headless/main.cpp)的双 World 共享读取、[构建测试](../../../tests/tools/asset/cook.cpp)的单 World 包内实例化和
[场景实例测试](../../../tests/engine/scene/scene_instance.cpp)的结构提交。完整验收还须在同一次运行中串起以下步骤。

1. 从固定包安装注册表，两个 World 同时请求同一份 `scene_asset`。推进到结构提交，逐一核对根、引用和世界矩阵。
2. 验证两个实例身份独立。关闭 A 后继续推进 B，确认 B 的组件仍可访问且没有重复实例。
3. 另跑一次，在加载完成前停止 A。核对 A 无迟到写回，B 仅提交一次。停止应用后只用 `poll()` 排空，检查实例与快照释放。

## 怎样判断任务可以验收

- 按[模块变更与性能采集](README.md#模块变更与性能采集)选择受影响的检查，随任务提交证据。专题用例编号独立于重建任务编号。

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
