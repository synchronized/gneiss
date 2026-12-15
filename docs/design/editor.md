<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 作者文档、撤销与保存

[目标设计](README.md) · [场景、预制体与实例替换](scene-prefab.md) · [编辑器与运行宿主协议](editor-runtime-rpc.md)

以跨文档编辑为例，分别核对作者数据、预览状态、磁盘保存点和 Play 输入。保存中断后应能区分已提交与未替换的内容。

## Schema-first Editor ED19–ED33（已确认）

- ED19 类型化不可变 Document State：领域结构可为原生值类型，组件及属性使用 Data Value；不强制整文档为 Value Tree。快照可用 shared_ptr&lt;const T&gt;，不假定 vector 结构共享。
- ED20 Document Store 管理生命周期、revision、dirty、历史；Adapter 负责候选构建、验证、编码、依赖，不自行提交。
- ED21 Property Access 统一 Drawer 的读取、权限、Mixed、Override 状态和编辑提交；Document/Prefab/Native/Remote 各自适配，不暴露长期可写指针。
- ED22 Drawer 按字段显式配置→类型配置→逻辑类型→Schema Kind→只读回退；不建 Inspector Plan。
- ED23 Metadata 独立导出，Type GUID + Property Name 定位，UI range 等不替代领域验证。
- ED24 首版内置与声明式 Drawer；Editor 扩展与 Gameplay 分离，不加载 Gameplay Inspector 代码。
- ED25 Command 表达意图，Handler 构建候选；不要求命令实现 undo，Prefab 编辑生成 Override 而非改 Resolved Graph。
- ED26 Editor 主执行域串行提交；后台准备候选，校验 expected_revision、Schema、领域及跨文档约束后统一发布、记录历史、通知。内存事务不等于跨文件磁盘事务。单文件候选写入、原子替换与持久化确认分离；替换后失败须报告实际提交事实，不假定旧文件仍在。关联保存组捕获一致快照，全部候选及恢复记录在首个不可逆替换前满足持久化条件；优先 roll-forward，按实际旧/新内容验证，未知内容停止自动覆盖，恢复幂等。无关 Save All 分别报告；不建立全局 Persistence Manager 或 WAL 数据库。
- ED27 Project 级线性 Undo History，跨文档事务整体撤销；before/after 为权威快照。可撤销事务在提交前准备 History Record 与 Cursor 更新，与 Document 统一内存发布；失败不移动 Cursor。不可撤销操作须明确授权。后台消费者在合法域捕获实际输入及依赖的一致 Snapshot Set。Undo/Redo 重新验证当前状态，冲突不强制覆盖。Preview 更新失败保留合法作者提交并独立恢复。History、Current、Candidate、Preview 分离统计，共享 Backing 按实际成本计费；按完整事务记录及明确条数/内存策略裁剪，不静默降级为不可撤销
- ED28 Revision 单调递增，Undo/Redo 恢复内容而非旧并发控制 revision；内容 Hash 可恢复，旧 revision 不复活。恢复作者 GUID 不复活已失效的运行时 incarnation；dirty 比较当前内容与实际成功保存基线（含必要 Schema Manifest 等保存语义），不依赖历史记录仍存在。Save 捕获拥有型不可变 Snapshot，允许后续编辑；完成时验证 Document 身份及目标，更新实际保存内容而非无条件清除 dirty。同一持久化目标最终提交串行化，旧候选不得覆盖已发布新版本；Save、Auto Save、Save As、Export 分别定义语义。Auto Save Recovery Snapshot 不默认覆盖正式文件或更新保存基线；Recovery、Backup、Auto Save 独立。正常相关写入前处理未完成恢复，未知内容冲突保留证据并限制相关写入。Watcher 仅提示变化，mtime/Hash/身份分离，自身保存事件按实际内容验证；Dirty 外部变化保留双方并报告冲突，Clean 可验证后 Reload。保存前检查不保证任意外部写入下的 CAS；首版不强制三方合并。
- ED29 Edit Session 持有临时候选，拖动仅更新 Preview，Commit 一次正式发布，Cancel 不改权威数据。
- ED30 多对象共同兼容属性支持 Mixed Value；批量编辑默认全成或全败，各实例独立生成 Override。
- ED31 Preview Synchronizer 独立，增量或重建；检查 document revision/catalog generation/session identity，丢弃过期结果；失败不撤销合法文档。
- ED32 Local Inspector 使用 Document Address/Logical Patch/Transaction，Remote 使用 Wire Identity/RPC/安全点；共享 UI 不共享 Native Access。Editor Catalog 整代导出 Schema、Metadata、Component/Asset descriptors、migration manifest；保留新架构用户类型演进所需历史 Schema（不补建旧引擎历史兼容链），原生迁移由独立工具执行，不导出指针或函数地址。Detached Schema 与 Native Reflection 独立，显示名称、Tooltip、Drawer 等纯 UI Metadata 不参与持久 Schema Fingerprint；离线验证明确范围，不冒充 Native/Domain Validation。
- ED33 Runtime Inspector 版本化 IPC 按需读取逻辑数据，首版优先只读；Play 独立进程，仅在明确开放写能力时允许显式写入，且需 Game 安全点验证，不默认写回作者数据。

候选接口：document_record{id,document_type,asset_id,location,revision,state}；document_ops{validate,encode,decode,dependencies,apply_command}；property_access.read(path)/submit(edit)；transaction_record{label,changes[document,expected_revision,before,after]}。快照擦除、历史预算、关闭文档后 Undo、IPC 编码待验证。

### Document 与 Inspector

EI01–02：Scene/Prefab/Material/UI/Animation Graph/Settings 等 Document 使用不可变领域快照（类型化结构及 Core Value）权威数据及 revision/dirty；领域 Adapter 定义约束。Preview World 为派生投影，失败保留合法 Document 并诊断/重建；Play World 独立。Prefab 权威为 Override Set 而非 Resolved Value。EI03–06：Inspector 直接消费 Data Schema，不建递归 Inspector Plan。Editor Metadata 独立导出为 editor_schema（owner type GUID + field name 等稳定身份，无原生指针），与 Data Schema 配套而非重复结构。默认 Drawer 按 Schema 类型选择，支持 display_name/description/range/step/group/order/hidden/read_only/drawer/color；范围提示不替代领域验证。Document Access 通过 Value Path/Transaction；Remote Inspector 通过 RPC 交换逻辑值，只有 Play 进程内的授权处理器可在安全点临时使用 Meta Value Ref。共享 Drawer 不共享可写借用，首版优先只读，允许的显式修改按实际领域保证报告结果。

### Transaction 与 Prefab

EI07–09、ED-D01=A：多 Document Transaction 记录 expected_revision，构建所有候选、Schema/领域/引用验证，全部成功才统一内存发布并记录历史、通知 Preview。Undo 权威保存 before/after 不可变领域快照（Prefab 保存 Override Set）；Patch/Diff 用于通知、同步、IPC；历史预算与结构共享成本待测。磁盘多文件不承诺原子写入。连续拖动使用 Edit Session，候选预览、结束合并一条 Undo，取消丢弃会话候选，按当前有效作者状态恢复预览，不覆盖并发提交。EI10：Edit 创建/更新 Override；Revert 移除意图；Apply 修改显式选定的合法来源层（Base 或 Variant）；Rebase 重新解析；冲突显式保留；多文档 Apply 统一 Transaction；遵守 D08，不从 Diff 反推覆盖意图。

### Play、Schema 与工具

EI11–12、ED-D03=A：从当前不可变 Document 快照及相关 Overlay 构建 Play Artifact Set，不强制保存、不导出 Preview World；独立 Play Process，首版独立 Game Window，支持 Camera Override 与可选独立 Debug Window；两者共享 Play World，窗口嵌入及 Frame Transport 后续。IPC 版本化 Handshake、Start/Stop、Log、World Snapshot、Inspect、显式 Edit Property、Select、Statistics；稳定身份/逻辑数据，不传 Meta Handle/指针，按需检查而非每帧全量捕获。EI13–14、ED-D02=A：独立 Schema Export Process 加载 Gameplay DLL、显式注册，导出 Data Schema + Editor Schema，验证后发布完整 Generation；Editor 不加载 Gameplay DLL。新架构历史文档按可用历史 Schema 打开，升级走 Migration；缺少历史 Schema 时保留原始数据并受限编辑；旧引擎格式仅按 PRC 一次性转换；缺失迁移/不兼容保留原数据并受限编辑，不静默丢字段。EI15：复用 Resource Import/Cook Pipeline，Editor 管理设置、依赖、进度、取消、诊断；Cooker 独立 CLI。EI16–17：Selection 保存 document_id/object_address；Gizmo 走候选 Transform、层级验证、Edit Session、Preview、Undo；keep_world 不可合法分解时失败不变。EI18：Play 期间允许编辑 Local Document；Local 与 Runtime 修改默认隔离，Play 修改默认不写回；显式 Live Edit 和 Apply Runtime Changes 延后，自动同步暂缓。

原 ED06–16 逐条历史定义未完整恢复；EI 契约为现行补充，不冒充历史编号。API、IPC 编码、磁盘恢复实现、Schema 配对和迁移、Drawer 权限、Undo 预算均待验证。

## 独立运行与调试视图

- RV01：保持独立 Play Process；Editor 不加载 Gameplay DLL。Local Scene View 保留 Document 的 Preview World 投影；Remote Hierarchy/Inspector 通过 RPC 访问 Play World，作者与运行时修改分离。
- RV02：首版先实现 Game Window 的 gameplay/debug Camera Override，再实现可同时显示的独立 Game Window + Debug Window；不复制 World 或 Render Scene。
- RV03：Debug Camera 为 Render View 输入，不修改游戏 Camera Component；切换观察模式不改变游戏模拟权威。输入路由区分 gameplay/debug，Picking 与选择使用 GC-A07 Wire Identity，修改在安全点提交。
- RV04：双窗口各自拥有 Render View、Camera、Surface/Swapchain，优先共享 Runtime Device、Render Scene 与资源；关闭 Debug Window 不结束 Play。按可见性及预算调度视图。
- RV05：Native Window Embedding 后续按平台评估；CPU Frame Transport、GPU Shared Texture、同进程 Gameplay Host 均非首版要求。Control Plane 不绑定画面传输。
- RV06：观察、拾取和双窗口交互以独立进程与明确的输入焦点为前提。Play 启动输入和 Live Edit 遵循 A03-D01/D02。

## A03-D01 / D02

- D01.1–4：捕获当前已提交 Document Revision 的不可变快照，允许后续编辑，包含相关未保存资产 Overlay；不强制保存，不从 Preview World 导出。
- D01.5–8：Overlay 属于 Asset Build Input，不默认属于 VFS；复用 Resolver/Cook Pipeline；独立逻辑 Artifact Set，底层内容缓存可复用；Runtime 正常加载 Cooked Asset。磁盘输入也须固定；后续编辑不改变已捕获输入。
- D02.1–4：允许 Play 期间编辑 Local Document；首版双向默认隔离；显式 Live Edit 延后，自动同步暂缓；Runtime 修改默认不写回。
- D02.5–6：Asset Hot Reload 与 Scene Live Edit 分离；未来复用作者地址、运行时身份、RPC 和现有事务，不自动传播 Editor AssetManager 的发布。
- 生命周期：Capture → Prepare → Launch → Handshake → Running → Stopping → Stopped；Prepare 失败不启动，崩溃保留作者数据，关闭释放临时引用。具体启动握手顺序、存储及 API 待实施核验。

## 编辑器与 Web 预览

遵循[PLT07 构建矩阵](platform-build.md)。原生编辑器的本地视图由 Vulkan 驱动。针对 Web 的资产构建、WGSL 检查和浏览器运行是不同步骤。需要验证 Web 效果时使用浏览器目标，不要求编辑器进程加载第二套 GPU Runtime，也不由此新增嵌入浏览器的要求。

## UI 回调与窗口切换

按 GI32 和 RV01–06，UI 普通事件回调同步返回。异步操作由所属 Document Scope 管理，结果返回时核对文档、控件、当前数据绑定与修订。若原回调请求销毁目标，后续默认动作不得重新激活它。跨到 World 的结构请求仍走授权入口。Debug Window 捕获输入只改变对应交互路由，不能直接改写 Gameplay Camera。切换观察模式时清理旧路由的积压，不影响未切换的玩家。详见[输入分配](input.md)、[文本编辑](text.md)和 [UI 发布](ui.md)。

## 编辑、保存与 Play

本节将 ED19–33、EI01–18、A03-D01/D02 放在同一条操作路径中核对。首版 Editor 为原生宿主，Play 独立运行。Editor 不加载 Gameplay DLL。验证浏览器运行时仍需独立 Web 目标，不由本轮增加 Web Editor 要求。

### Inspector 展示的值来自哪里

| 位置 | 读取依据 | 修改影响 |
|---|---|---|
| Local Inspector | 作者 Document 与已配对的 Schema、Metadata，Prefab 同时显示覆盖来源 | 经 Command 与 Transaction 发布，可进入项目 Undo |
| 拖动、Gizmo 或连续编辑 | Edit Session 临时候选及其起始版本 | 更新预览。Commit 成功才形成一条历史，Cancel 丢弃候选 |
| Preview World | 指定文档版本、依赖集合与 Catalog 代生成的运行时投影 | 可重建。同步失败保留合法作者数据，报告所显示的版本 |
| Remote Inspector | Play 会话内通过协议取得的运行时快照 | 首版优先只读。已获授权的运行时修改不自动进入本地文档或 Undo |

**例子**　场景 S 引用门的 Prefab P，P 又引用材质 M。磁盘中 M 为灰色，用户把 M 改为蓝色并提交到 Document，尚未保存。随后拖动到红色，尚未结束编辑。此时若直接捕获 Play 输入，M 是蓝色。若界面选择先结束拖动，必须等编辑事务成功后再捕获，才能得到红色。取消拖动不改已提交的蓝色。遇到校验失败应显示失败原因，不把临时预览当作有效构建输入。首版是否在点击 Play 时主动结束编辑仍是交互选择。

### Schema Export 与属性编辑

1. 独立导出进程按目标项目与构建装载匹配的 Gameplay 代码，生成同一批 Data Schema、Editor Metadata、领域描述和迁移信息。Editor 在候选完整性、类型引用和配对检查通过后整代切换。导出进程异常退出或文件残缺时，不将部分新结果混入旧 Catalog。
2. 现有 Catalog 只能继续服务仍相容的文档。遇到未知类型或缺历史 Schema，保留不透明原数据，限制无法证明安全的编辑和重新编码。不可用空对象覆盖原值。仅改变 Tooltip 可刷新显示，不构成持久数据迁移。原生迁移仍由独立工具处理。
3. Inspector 重新按作者地址、组件实例和逻辑属性路径定位，核对权限与类型。多选时 Mixed 表示各值不同，不是要回写给所有对象的默认值。若部分目标只读或类型不兼容，默认批量修改整体拒绝。UI 范围提示不能替代领域校验。
4. Catalog 在编辑中换代时，旧 Drawer 及后台结果不得直接覆盖新状态。重新解析路径并验证操作，无法确认兼容时保留冲突供处理。明确区分离线验证通过、原生验证通过和目标平台运行通过。

### 一条跨文档 Undo 如何成立

将实例属性 Apply 到 P 时，在同一个候选集合中修改 P 的目标层和 S 的相应 Override。先验证引用作用域、依赖、目标版本及最终约束，再准备 before/after、历史预算和 Cursor。所有必要条件满足后，Editor 在主执行域统一发布文档与历史。任一项失败都不推进 Cursor，也不通知下游使用半份结果。成功后 Preview 失败只能使投影过期，不能撤销该次作者提交。

Undo 与 Redo 对整个记录重新验证。恢复内容时使用新的单调 Revision，不能复用旧并发凭据。若某文档已关闭且当前无法安全取得对应版本，建议先报告阻塞并保留历史位置，不跳过这个文档做部分撤销。自动重开策略待确认。历史被裁剪后仍使用实际保存基线判定 dirty。

| 操作 | 当前文档 | 正式保存基线 | 预期状态 |
|---|---|---|---|
| 磁盘内容 A，提交 B 并启动异步保存 | B，修订 11 | A | 有未保存修改 |
| 保存未结束，继续编辑为 C | C，修订 12 | A | 有未保存修改 |
| 同一目标确认 B 已保存 | C，修订 12 | B | 仍有未保存修改 |
| Undo 回到 B | B，修订 13 | B | 内容与保存语义一致，清除 dirty |
| Redo 回到 C | C，修订 14 | B | 再次标记 dirty |

修订 11 的 Preview 即使和修订 13 内容相同，仍需核对文档实例、当前修订、依赖、Catalog 与会话。内容复用和发布资格分开判断。保存任务若遇到关闭重开或 Save As 改变目标，应记录原目标的实际结果，不能清除新目标的 dirty。

### 保存过程中崩溃

同一目标最终提交串行协调。旧候选晚到时，若目标已接受更新的保存结果，不允许再次覆盖。文件已经替换但持久化确认失败时，显示实际替换事实与未确认状态，不能默认为旧文件尚在。Auto Save 恢复副本不更新正式保存基线。无关的 Save All 项分别报告。

关联保存组在首个不可逆替换前准备完整候选与可恢复记录。恢复时先检查全组。能确认已是新内容的项跳过，仍为预期旧内容的项在候选可用时继续完成。未知内容、缺少必要候选或记录损坏时停止自动覆盖，保留可诊断证据。再次启动可从实际文件状态重新核对，不仅依赖上次写下的进度。此流程不保证任意外部写入下的原子比较替换。

### 启动、运行与退出

- **Capture** 由 Editor 固定已提交的相关文档和磁盘输入。后续编辑不改变这次输入，见[资产构建](asset-pipeline.md)。
- **Prepare** 构建独立的 Play Artifact Set。失败或取消时不启动新进程，不把上次成功产物标为本次结果。
- **Launch 与 Handshake** 区分进程已创建、连接已建立和运行已就绪。项目、构建、Schema 或必要能力不相容时，报告失败并对已启动的候选执行清理，不能仅凭端口连通显示 Running。
- **Running** 本地继续编辑，Play 使用已捕获的输入。关闭 Debug Window 仅释放该视图。远端控制与修改按[远端检查与断线](editor-runtime-rpc.md)处理。新建本地文档版本不隐式热替换正在运行的场景。
- **Stopping 与 Stopped** 停止新请求，收尾订阅和待处理观察。已启动进程仍可能访问产物，须在实际访问结束或合法移交后释放临时引用。进程崩溃不回写作者数据，断线本身不证明进程已退出。正常结束和异常退出分别记录。
