<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Gneiss Runtime 当前设计

源码基线为 `01e1e191`，整理于 2026-11-30。本文描述 `gneiss_runtime` 的生产调用链，供架构重构时核对行为。工程格式、Application 公共阶段和 IPC 消息格式分别以对应 Reference 为准。

## 1. 从 Editor 点 Run，会得到什么

如果把 Play World 理解为“这一次试玩中实际推进的世界”，它对应的是 **Runtime 会话拥有的 World**。Runtime 的范围更大：它是可以独立启动的可执行程序，负责读工程、创建窗口和服务、装入场景、推进 World、提交画面和退出。Editor 启动它时，两边各有进程、Application 和 World。Runtime 从磁盘工程装入启动场景，Editor 的作者文档及其本地 World 继续由 Editor 持有。

```text
Editor 进程                                      Runtime 进程
作者文档 ──保存──> 工程文件 <───────────────────── 按工程根目录加载
   │                                            │
   └──投影──> Editor 本地 World                  └──实例化──> Runtime World
                                                                  │
远程属性输入 ─────────────── IPC 请求 ────────────────────────────> 写入组件
Runtime 检视镜像 <────────── IPC 快照 ──────────────────────────── 采样活动场景
                                                                  │
                                                                  └──> 渲染服务 ──> Runtime 窗口
```

Editor 收到的是活动场景的可检视数据、命令回执、统计和日志。即使协议发来“全量快照”，“全量”的范围也只是这次检视采样的节点集合。Editor 无法据此还原整个 ECS、服务内部状态，或重放两次采样间发生的每次变化。独立启动时没有 Editor 连接，场景加载、模拟和窗口渲染仍然成立。[Runtime 入口](../../legacy/runtime/main.cpp) · [Editor 启动子进程](../../legacy/editor/runtime/runtime_process.cpp) · [Editor 当前设计](editor-current-design.md)

## 2. 哪个对象拥有哪份状态

| 对象 | 持有或借用 | 有效范围与修改入口 |
| --- | --- | --- |
| `app::application` | 提供注册表以及窗口、渲染、输入、文件、资产等服务。宿主提供任务执行器 | 执行启动、帧阶段和停止回调。World 和加载器在其服务仍可用时释放 |
| `runtime::session` | 借用 Application，拥有 World、`world_render_binding` 和场景加载器 | 在所属线程初始化、推进、同步和关闭。宿主通过 `session.world()` 与 `session.loading()` 借用对象 |
| `world` 与 `scene_instance` | World 管理运行实体和场景实例。宿主持有活动实例的句柄 | 模拟和远程属性命令修改运行数据。换场景时在同一 World 创建下一实例，然后卸载上一实例 |
| `runtime_scene_loader` 与 `scene_reload_state` | 加载器持有在途请求及当前场景句柄。重载基线持有来源内容强引用、实例句柄、作者地址到运行实体的关联 | 加载完成后在所属线程实例化。重载用旧来源和新来源计算要应用的修改，基线不延长 World 的寿命 |
| `runtime_scene_inspection` 与 `runtime_property_editor` | 前者记录上次采样、远程身份和实体映射。后者借用 World 和检视器，记录远程属性写入修订号 | 宿主激活另一场景时重建检视身份和属性编辑上下文 |
| `runtime_ipc_session` 与 Editor 镜像 | Runtime 管理连接、命令分派和待发消息。Editor 独立持有 `runtime_scene_mirror` | 传输层处理网络 I/O，Runtime 主线程在帧阶段消费命令。Editor 从完整接收的批次更新自己的镜像 |

`runtime/application.cpp` 把这些对象接入 Application。回调共享的 `runtime_context` 汇集借用指针、在途工作和报告时钟；判断谁负责释放某个对象，要看会话和宿主实际持有的成员。[宿主装配](../../legacy/runtime/application.cpp) · [会话定义](../../legacy/runtime/session.hpp) · [会话实现](../../legacy/runtime/session.cpp)

## 3. 从进程启动到第一帧

1. **准备类型和工程。** 入口创建含引擎与 IPC 类型的注册表。宿主解析启动参数、读取工程描述，按工程配置取得资产根目录、启动场景以及可选的输入映射和环境。Editor 启动子进程时额外提供 IPC 地址、端口和令牌。
2. **建立运行环境。** 宿主创建任务调度器和 Application，随后注册各阶段回调。若工程指定环境，启动回调发起加载，由后续更新处理结果。会话从 Application 的注册表创建 World，建立 World 到渲染服务的绑定，再构造借用两者所需服务的场景加载器。
3. **提交输入、连接和场景请求。** 宿主提交配置的输入映射，初始化检视上下文；带 IPC 参数时连接 Editor，并接入 IPC 日志。随后向加载器提交启动场景 URI。输入请求未完成时，`runtime.await_input` 可以使启动保持等待。
4. **分别观察就绪条件。** IPC 握手完成表示双方能按协商能力通信；场景进度到 `applied` 表示运行实例已激活；首个完整检视批次到达后，Editor 才能显示该实例的远程节点。场景的视觉资源批次还有自己的完成时刻。诊断“已经连上但层级为空”时，要分别检查场景进度和首个检视批次。

[宿主启动回调](../../legacy/runtime/application.cpp) · [Application 生命周期](../reference/application.md) · [工程配置](../reference/project-format.md)

## 4. 一帧如何执行，暂停影响到哪里

下表只列与 Runtime 宿主有关的工作。各阶段的完整约定见 [Application 参考](../reference/application.md)。

| 阶段 | Runtime 的工作 | 可观察结果 |
| --- | --- | --- |
| 事件与完成处理 | 处理窗口关闭；协作式调度下推进就绪任务；泵送 IPC，处理已到达的控制或业务命令 | 暂停、恢复和停止在所属线程生效。同一轮有多条控制消息时，模拟阶段读取处理后的最终状态 |
| 更新 | 处理环境与资产工作、推进场景加载，调用 `session.update(time, paused)`，再报告检视数据和统计 | 独立运行时推进 `world.update(time)`。有 IPC 会话时，只有会话处于 `running` 才推进模拟 |
| 同步 | `session.synchronize()` 先调 `world.flush_changes()`，再调渲染绑定的 `synchronize()` | 已提交的 World 变化可进入渲染表示；通知 Editor 走上一行的报告路径 |
| 呈现 | 表面尺寸非零时选择运行相机，生成视图并向渲染服务提交帧；没有相机时追加空视图 | 表面尺寸为零时跳过提交。普通显示帧遇渲染背压可跳过，下轮按当时的视图再生成 |

例如，点 Pause 后，游戏系统停止随 `world.update` 前进；连接仍能接收远程属性命令，加载器仍可激活场景，后续采样和渲染仍可显示新值。因此“暂停时仍能改属性并看到画面变化”符合当前行为。[帧阶段注册](../../legacy/runtime/application.cpp) · [模拟、同步与视图选择](../../legacy/runtime/session.cpp) · [暂停与恢复](../../legacy/runtime/ipc/inbound/control_commands.cpp)

## 5. 打开另一场景与重载当前来源

**打开场景。** `runtime_scene_loader::request` 接受场景请求并开始异步加载。就绪信号由所属线程的 `advance()` 消费。加载器取得场景内容快照，组合场景与 Prefab 描述，枚举资源依赖，提交视觉资源批次并准备实例化使用的资源绑定。随后在同一个 World 创建候选场景、实例化对象、按描述设置主相机，并记录作者对象与实体的关联。

实例化或设置主相机失败时会卸载候选实例，此时原活动场景仍在。成功切换时，加载器卸载旧场景，再调用宿主的 `after_activate`。宿主记录新来源、递增检视会话号、更新来源身份映射、丢弃待发的旧场景检视数据，并要求下一批发完整快照。如果此回调失败，错误向上传播，旧场景已经卸载。视觉资源批次稍后完成，其中某项失败会按资源 URI 记日志。[加载与替换顺序](../../legacy/runtime/scene/runtime_scene_loader.cpp) · [激活后重绑](../../legacy/runtime/application.cpp)

**重载来源。** Editor 通知某个资产修订后，Runtime 按资产类别分派。活动场景及其引用的 Prefab 走结构重载；与活动场景无关的场景或 Prefab 通知不会修改此实例。结构重载取得新的来源内容，组合前后两个版本，结合作者地址和当前运行对象协调修改，再应用到现有实例。进入应用步骤时将基线标记为未同步，成功后才替换内容并恢复同步标记。应用失败后，后续请求会检查该标记，不能继续将未确认的状态当作可靠基线。

材质发布、纹理、渲染材质和静态网格另有加载路径。资产重载器跟踪请求、结果与已应用修订；Editor 保存文件成功、Runtime 接受重载请求、对应资产修订应用成功，是三个独立结果。[重载基线](../../legacy/runtime/scene/runtime_scene_loader.hpp) · [结构更新](../../legacy/runtime/scene/runtime_scene_loader.cpp) · [资产修订处理](../../legacy/runtime/assets/runtime_asset_reloader.cpp)

## 6. Runtime 与 Editor 之间传什么

Editor 启动本地 TCP 服务，Runtime 作为客户端连接。会话处理握手、能力协商、心跳与断开，业务按协议域分派。下表按调用者想完成的动作列出主要路径。[IPC 参考](../reference/platform-ipc.md) · [会话实现](../../legacy/runtime/ipc/runtime_ipc_session.cpp)

| 动作 | Editor → Runtime | Runtime → Editor |
| --- | --- | --- |
| 控制试玩 | 暂停、恢复、停止 | 就绪、控制状态、关闭通知或协议错误 |
| 打开场景 | 请求加载、取消请求 | 对应请求的进度、是否可取消、应用或失败结果 |
| 刷新资产 | 请求重载、取消或重新同步 | 对应修订的处理结果 |
| 查看运行层级 | 需要新基线时请求重新同步 | 活动场景的完整或增量检视批次 |
| 修改远程字段 | 发送对象、字段、期望修订和值 | 返回该命令结果；成功时带实际值与新修订 |
| 观察运行状况 | 建立支持相应能力的会话 | 日志事件与定期统计，独立于场景批次 |

### 检视快照的范围、频率与恢复

- **采样。** 有活动场景、已连接且支持检视协议域时，宿主按约 100 ms 的间隔在所属线程遍历活动实例。节点数据包括对象与父对象身份、名称、局部变换、可捕获的组件描述，以及可用的作者来源身份。普通作者节点按 UUID 关联，Prefab 节点按实例 UUID 和来源节点 UUID 关联；运行中新建的节点也可有远程身份。单次检视支持的节点上限为 4096。
- **比较。** 首次采样或强制重同步生成完整批次。随后与上次采样比较，对新增或变化节点发 upsert，对消失节点发 remove。内容相同时跳过发送。例如，一个节点在两次采样之间移动又回到原位，且其他检视数据相同，Editor 看不到这段中间运动。
- **交付。** 批次携带检视会话号、序号和分片位置。Editor 收齐同一批次再更新镜像，检查会话与序号；发现缺口时可请求完整基线。如果 Runtime 已有检视数据待发、暂时不能再排入新批次，宿主标记下一次采样发完整快照。切场景后旧会话对象失效，即使节点名称相同也要重新定位。
- **统计。** 宿主另按约 250 ms 报告帧号、帧间隔、活动场景节点数、World 实体数、IPC 待写数与已丢弃事件数。场景节点数和 World 实体数是两个单独的计数。两个时间间隔都是随帧检查的采样门槛，实际到达 Editor 的时间还取决于帧推进和传输。

[场景采集与差异计算](../../legacy/runtime/inspection/runtime_scene_inspection.cpp) · [采样调度与背压处理](../../legacy/runtime/application.cpp) · [Editor 镜像组批与恢复](../../legacy/editor/inspection/runtime_scene_mirror.cpp)

### 改一个值，何时算写回

1. Editor 从镜像选中对象，带上检视会话号、远程对象的 `value/generation`、组件类型 GUID、字段 ID、期望修订和值。远程对象 ID 可在本会话定位运行实体，关联作者文件还需要来源身份。
2. Runtime 验证会话与对象，按“对象、组件类型、字段”检查修订，从注册表确认字段可写，再写入 World 并读回实际值。成功回执带 `canonical_value` 和递增的修订号；过期修订、失效对象或只读字段有各自的拒绝结果。这个修订号只跟踪该入口的字段写入。
3. 命令回执回答“这次写入得到了什么结果”。镜像由后续场景采样更新。因此同一时刻可以已经收到成功回执，而层级仍显示前一批数据。
4. 例如磁盘里某节点的局部位置为 3，试玩中移到 5。Editor 可以在远程镜像看到 5。要把这个变换带回作者场景，需要显式执行 **Apply Runtime Transform**，凭作者身份定位目标，生成作者编辑命令；还要保存文档才会更新磁盘。只有运行身份的临时节点缺少这条路径所需的作者目标。

[Runtime 属性写入](../../legacy/runtime/inspection/runtime_property_editor.cpp) · [Editor 的远程检视与写回](editor-current-design.md)

## 7. 停止与故障处理

窗口关闭、Editor 的停止命令或配置的停止文件都可触发退出。控制命令先将会话置为 `stopping` 并请求 Application 退出。连接发生不可恢复错误时，宿主记录 IPC 故障并请求退出；独立运行则从启动起就没有这条连接。

停止回调先关闭材质发布入口、停止场景加载、释放在途资产工作并取消输入请求，然后解除属性编辑与检视的借用，卸载活动场景。会话依次释放加载器、渲染绑定和 World。Application 主循环返回后，若 IPC 仍正常，宿主发送关闭通知，解除日志订阅、刷新日志并停止 IPC。这个顺序保证清理场景及其绑定时仍可访问 World 和所需服务。[停止回调与退出结果](../../legacy/runtime/application.cpp) · [会话释放顺序](../../legacy/runtime/session.cpp)

## 8. 重构时可复用的验证入口

| 要保持的可观察行为 | 现有测试入口 |
| --- | --- |
| 握手、控制命令、会话状态以及请求分派 | [IPC 会话](../../legacy/tests/runtime/runtime_ipc_session_test.cpp)、[命令路由](../../legacy/tests/runtime/runtime_ipc_command_test.cpp) |
| 打开场景能取得加载结果，运行时可以跟踪资产修订 | [场景加载](../../legacy/tests/runtime/runtime_scene_loader_test.cpp)、[资产重载](../../legacy/tests/runtime/runtime_asset_reloader_test.cpp) |
| 来源变化通过活动实例和来源身份应用 | [场景结构重载](../../legacy/tests/runtime/scene_structural_reload_test.cpp)、[Prefab 结构重载](../../legacy/tests/runtime/prefab_structural_reload_test.cpp) |
| 远程对象的创建、更新、移除能形成批次，Editor 能识别需要重同步的情况 | [Runtime 检视](../../legacy/tests/runtime/runtime_scene_inspection_test.cpp)、[Editor 镜像](../../legacy/tests/editor/runtime_scene_mirror_test.cpp) |
| 过期的远程字段修改能得到拒绝回执；启动时的异步输入和停止信号有进程级入口 | [属性写入](../../legacy/tests/runtime/runtime_property_editor_test.cpp)、[异步输入启动](../../legacy/tests/runtime/async_input_startup_test.cmake)、[停止协议](../../legacy/tests/runtime/stop_protocol_test.ps1) |
