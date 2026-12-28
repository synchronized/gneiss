<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 总体架构与执行域

[目标设计](README.md) · [目录、分层与目标依赖](repository-layout.md) · [宿主、执行域与关闭](runtime-lifecycle.md) · [World、实体与组件存储](world.md)

从一次宿主更新看职责分工。先按 LA 判断谁能依赖谁，再按 GC 判断哪个执行域可以修改状态。

## 跨领域约束

- AC01 Application/Project Host 为 Composition Root；World/Asset 依赖窄 Catalog View 与必要 Generation Lease，不反向依赖完整组合实现。
- AC02 Asset 不依赖 Render；World 不依赖全部具体领域实现；Pipeline 不依赖 Editor UI；领域 Adapter 由 Host 组装。
- AC03 公共类型明确所有权、线程约束、跨挂起有效性；handle 名称不代表统一强所有权。
- AC04 原生借用、EnTT View/Iterator、Meta Ref、Scratch 默认不跨 await；保存稳定身份并重新解析、验证发布资格。
- AC05 Snapshot 保活 Payload、Allocator、Budget、依赖及销毁代码；可超过 Manager，不默认超过 Application。
- AC06 事务分类：Data Patch 原值不变；Document 多文档内存原子；Prefab 纯逻辑冲突；Scene 候选失败保留旧；Component Update strong/basic/unsupported；Asset/Binding/Import 候选发布；System Update 不回滚；多文件无崩溃原子保证。
- AC07 Strong Commit 优先无失败发布，分配/IO/验证/准备前置；否则完整补偿或降低保证。
- AC08 首版 Scene 后台纯逻辑及异步准备，独占安全点原位构建、不挂起，候选不可提前可见；EnTT Signal/领域观察者也需隔离，失败清理候选并保留旧 Scene。
- AC09 Identity Dictionary：持久 GUID（Asset/Source/Component Type/Schema/Object/Component Instance/Prefab Instance/Override/Stage）按作用域；Property Name 非 Property ID；Chunk 局部；运行时 Entity Generation/World/Scene Instance/Reflection Generation/Revision/Request Generation 不默认持久化；内容 Import Key/Logical Hash/Blob Hash/Package Hash/Build Identity 不代替逻辑身份。
- AC10 不强制包装所有 GUID；组合地址与不同有效性规则使用结构化类型。
- AC11 禁止 Worker 阻塞等待 Game/Render、Job 等待 IO/Task、持领域锁跨挂起及预算互等；Web 非阻塞。
- AC12 Control 域为串行状态所有权，不默认专用线程；实际 Executor 映射待验证。
- AC13 Shutdown 按依赖交错推进，保持必要 IO/Timer/Executor/Jobs/GPU completion；Timeout 不授权释放仍被访问的内存。
- AC14 区分长期架构契约、首版实现、后续扩展；不一次性实现全部能力。
- AC15 Caors 权威提供基础类型、Memory、Meta、Data、Serialization、Execution、Async、Jobs；Granit GPU、EnTT ECS；Gneiss 领域适配，不复制通用基础设施。
- AC16 纵向集成检查点（非版本范围）：Application→注册代→Loose Mesh/Texture→Scene Decode/Prefab Resolve→Component Install/Bind→Async Asset→System→Render Binding→Editor Edit/Preview→Shutdown。

## 工程布局与命名（FS01–08，按 GRL/CNP/GAM 修订）

- FS01：按层优先、层内按领域组织，不设重复通用 Core。
- FS02：engine/include/gneiss 与 engine/src 镜像，公开头 .h。
- FS03–04：IO/VFS 独立逻辑领域，命名遵循 CNP/GAM。
- FS05：游戏宿主归 runtime/app；独立 Play Process 保留。
- FS06：开发验证归 examples/tests，不要求独立 sandbox 产品。
- FS07：gneiss::engine 为正式默认 assembly target，不强制单一物理库。
- FS08：开发期资产工具归 tools/asset，公共 include/gneiss/asset_tools，CLI tools/assetc；正式公共 namespace gneiss::asset::tools，不进入游戏运行时。

## 分层契约

| ID | 现行规则 |
|---|---|
| LA01 | 按 GRL 领域模块及单向依赖组织；Application 负责组装，Caors 提供通用基础设施。Editor/Tools 为独立宿主。 |
| LA02 | 上层依赖下层，禁止循环依赖。 |
| LA03 | 同层允许明确单向依赖。 |
| LA04 | Resource Data 不依赖 Function Runtime；资产可独立于 World、共享不可变 Snapshot。 |
| LA05 | Component、事件、命令、查询结果归所属领域 Data，不集中到全局 Component 模块。 |
| LA06 | 默认通过 Meta/Serialization/Schema 表达持久化，不复制所有 Component 字段；配置与运行时状态生命周期不同时才拆分。 |
| LA07 | 复杂领域按需分 Data/Core/Runtime，不强制目录或 Target。 |
| LA08 | Animation Runtime 可依赖 Physics Query；Animation Core 保持独立。 |
| LA09 | Physics 不依赖 Animation。 |
| LA10 | Character/Ragdoll/Physical Animation 等组合功能可直接依赖多个领域。 |
| LA11 | 不强制 Integration 中转；单向调用、ECS 数据、Owned Packet、Task、Signal 按语义选用；宿主负责生命周期协调。 |
| LA12 | Import/Cook 与 Runtime 编译依赖分离。 |
| LA13 | 直接复用 CAORS result<T,E=error>、基础 error、unexpected、Assert/Verify/Fatal、Async 取消与异常契约；领域错误独立，不复制通用机制。 |
| LA14 | 目录分层不强制命名空间嵌套；既有领域 namespace 保留，资源类型具体 namespace 在 GM00 核对，不因移动目录自动改名。 |
| LA15 | 逻辑模块不必一一对应 CMake Target。 |

Resource Data 归 Resource Layer；Asset Manager Core/Cache 归 Infrastructure；具体 Loader/Payload 按依赖归层；Importer/Compiler/Cooker 归独立 Build Tools。Scene/Prefab 资产数据归 Resource；纯逻辑展开、Override/Rebase/引用重映射归 Scene Resource / Resolver，可由工具复用且不创建 Runtime World；实例化归 Scene Runtime Integration。Resource Data 不依赖领域运行时；Graph 节点配置可由 GUID/Value/Schema 表达，不直接持有运行时节点。Asset 不依赖 Render，ECS 不依赖 World，Input 不依赖 UI，Text Layout 不依赖 GPU。

## GR04–05 宿主集成（GI43、EI11–15）

默认帧顺序：Platform Poll → Input Routing（必要时刷新 Hit Test Layout）→ 发布 Frame Snapshot 并保留待分配的 Fixed 输入 → Game Completion / Script Ready 安全点 → GR03 Fixed/Variable Update → UI 命令、Binding、Tween、Style、Layout → Text/UI Paint → Render Submission。每个实际 Fixed Tick 在运行前按 World 和 Player 固定自己的输入，零步不消耗待分配的边沿。见[输入分配](input.md)、[文本编辑](text.md)和 [UI 发布](ui.md)。此细化覆盖 GR03 中未明确的输入/UI/脚本顺序，不改变 Fixed Physics 权威。Lua 普通回调不挂起；每 World/阶段集中进入 VM。

Editor 是独立宿主，Runtime 不反向依赖 Editor。Editor 不加载 Gameplay DLL；独立 Schema Export Process 生成 Data Schema + Editor Schema；独立 Play Process 加载 Gameplay DLL，首版独立 Game Window，支持 Camera Override 和可选独立 Debug Window（ED-D02/03=A；RV01–06）。IPC 只传稳定身份和逻辑数据。Preview World 是 Document 投影。Play 捕获已提交的作者状态及固定依赖，包含相关未保存修改，不从 Preview 导出。详见[编辑、保存与 Play](editor.md)。

## GR02 — 宿主与关闭（GI01–02、GI15，已确认）

Engine Context 仅组装服务，领域对象显式接收所需依赖；Native Game/Render 首版同物理线程、逻辑阶段分离。Frame Service 属 Gneiss，next_frame 保证下一帧而非下一 poll；next_fixed_tick、sleep_game_time 通过 CAORS completion/cancellation 实现。Game/Real/Fixed/Audio Sample Clock 独立。
关闭采用交错 Drain：停止领域 admission 和 World/Audio/Render 生产→取消关联 scope→持续推进 IO、Async、Jobs、Game/Render executor、GPU completion、audio quiescence→释放已无访问的领域对象→关闭 Asset、IO/VFS→确认 Async Runtime/Jobs drain→停止 Timer/Executor→按依赖释放 Registry、Memory、代码。不是逐项阻塞的线性函数；已接受操作的清理通道保持可用。

## GR06 全局契约（GC01–GC10，现行）

- GC01：采用 LA01–15、BA01–15；允许合理单向领域依赖，禁止循环；不强制 Integration 中转。
- GC02：GUID 是持久逻辑身份；Runtime ID 不持久化；Handle 所有权由领域定义；Reference 通常不保活；Snapshot/Lease 保活；View/Ref 借用。Index+Generation 需 Owner 验证，防止跨 Context 混用；共享内部 slot_map 仅候选，不加入 CAORS 公共 API。
- GC03–04：执行域不等于物理线程。Game/Render 首版同主线程分阶段，UI/Lua 在 Game 域串行；后台 CPU、IO、Jolt 与 Audio RT 分离。进入 executor 不自动授予 World 访问权限。跨域传递拥有型 Value/Buffer/Packet、不可变 Snapshot、明确 Lease、稳定身份及有并发契约的 Operation State；不默认传递裸指针、ECS iterator、value_ref、scratch、Lua stack reference。
- GC05：Document→Preview→Render；Source Asset→Cooked Artifact→Runtime Asset；物理权威对象 Physics Pose→World Transform→Render 插值；UI Document→Layout→Draw List。派生数据不得隐式反写。Prepare→Validate→Publish→Retire 为共同原则，不意味着统一 Snapshot Manager 或外部副作用回滚。
- GC06：软件版本、Format Version、Document Version、Type Schema Version、Asset Revision、Artifact Version、IPC Version、Runtime Generation 独立。历史 Schema Manifest 见 Resource；缺失历史 guided schema 时拒绝猜测解码。
- GC07：业务失败直接使用 CAORS Result/基础 error，Async 取消 operation_cancelled，异常在执行边界捕获，契约违反 Assert/Fatal；各域独立 Error，统一 Diagnostic（severity/code/message，可选领域身份和来源）；Audio RT 只写预分配事件/统计。GPU/Audio device lost 由领域恢复或关闭。
- GC08：Application 配置总预算及领域配额，领域负责回收；共享 backing 明确计费归属；GPU、IO、Audio 尚在使用时不得回收。CAORS Resource Budget 为基础，不引入万能回收器。
- GC09：GN-D01=A，Native 与 Web 均为正式验收目标；Web 首版单线程、Manual/串行、Fetch、静态链接、非阻塞关闭、音频交互解锁；Editor/Cook/Play Process 不作为 Web 首版目标。Jolt/Lua/Granit 等实际 Web 能力待验证。轻量 capability 查询（线程、本地文件、动态模块、音频设备），非 Service Locator。
- GC10：GN-D02=A，按 Caors → Granit → Gneiss 顺序正式实施并固定已验收 commit；GN-D03 修订为纵向检查点不定义版本范围。交接条件见[重建边界](reconstruction.md)。

| 对象 | Game | CPU Job | Render | Audio RT |
|---|---|---|---|---|
| World 结构 | 写入安全点 | 禁止直接变更 | 禁止 | 禁止 |
| Component | 按阶段 | Access Declaration | 禁止 | 禁止 |
| Asset Snapshot | 允许 | 允许 | 允许 | 预先保活的实时安全数据 |
| Meta Registry | 允许 | 允许 | 允许 | 不使用 |
| Lua VM / UI Tree | Owner 域 | 禁止 | 禁止 | 禁止 |
| Retained Scene / GPU | 按 Render 域契约 | 仅明确授权的数据准备 | Owner 域 | 禁止 |
| Audio Mixer | Control 命令 | 禁止直接访问 | 禁止 | Callback 权威 |

## 应用与宿主

### APP01–02 组装与所有权

Application + Engine Context，无全局 Service Registry。Engine Context 显式组装服务。Application 拥有执行设施与 IO，Project Host 管理项目 VFS 绑定、AssetManager 和 Reflection Generation（registry/plans/schemas），组装入口不重复拥有服务；typed accessors cpu_scheduler/async_runtime/jobs/vfs/assets/registry。模块只接收实际依赖，不接收整个 context。Memory/Logging/StringName 进程级；Input/Window 归 Application，Render Context 归 Application 或 Render Host；World Owner 持有 state，Editor 持有文档。工具可独立组装部分服务。Headless 不创建假 Renderer；构建依赖隔离需验证。
### APP03 初始化关闭

Application 先完成不依赖异步运行时的自举，建立所需执行设施与 IO。Project Host 在项目使用前发布验证通过的反射代、准备挂载和资产服务。按配置建立领域依赖后再发布 World。失败或停止时只清理已经建立的依赖，不发布半初始化对象，不原地重启。生命周期按 RL01–24，Running 描述执行状态，Faulted 描述健康状态。各领域交错排空，外部回调仍需的执行设施保持可用。见[Headless 启动与关闭验收](runtime-lifecycle.md)。

### A04.8 Shutdown / Drain 跨领域协调（现行）

- Shutdown 采用 Stop Admission → Drain → Release 的领域局部契约；`request_stop` 只发起停止，不代表关闭完成。
- 不建立单一全局逆向依赖 DAG，也不建立通用 Shutdown Manager。Composition Root / Lifecycle Coordinator 依据实际依赖协调领域阶段；各领域拥有自己的 Admission、Cancellation、Drain、Completion 与 Release 条件。
- 各领域阶段允许交错推进，不要求先完整关闭 World、再完整关闭 Render、再关闭 Services。依赖服务必须保持可用，直到最后一个使用者及必要清理路径结束。
- 普通业务接纳停止后，仍须保留必要的 Completion、Executor、Timer、IO 回调、Jobs 推进及 GPU Completion 路径。禁止用超时、窗口关闭或 Scope Drained 推断其他领域已安全释放。
- World 关闭前排空 Scheduler Run、已接纳结构事务、World Request Endpoint、World Scope、外部回调及借用；关闭 World 不取消其他 World 对共享 Asset Operation 的需求。
- AssetManager 停止新接纳，处理 Waiter/Producer 取消与终态交付，排空其拥有的 Operation 后关闭 Entry/Map；独立 CPU Snapshot 按自身依赖寿命释放。
- Granit 停止新的 View/Frame/Acquire 接纳，处理未提交 Recording 与 Acquired Image 的合法取消/清理；已接纳 Submission 必须进入可观察终态并按 Backend 安全条件 Retirement。Presentation Release 与 GPU Completion 分别满足，方可释放对应资源及 Swapchain Generation。
- Window 关闭先停止该目标的新 Acquire，完成/取消合法 Presentation Lease，按 GPU 与 Presentation 两种寿命退休 Swapchain，再释放 Surface 和宿主 Window。单窗口关闭不关闭共享 Device。
- Device Lost 是 GPU Submission 的终态故障，不等于 Native Resource 已可安全销毁；设备丢失后的清理由 Granit Backend 按其安全契约处理，不伪造成功 Completion。
- Web / 外部驱动平台不得阻塞等待；宿主持续 tick/pump 直到可观察的关闭终态。页面被强制关闭不保证异步清理完成，关键持久化不得仅依赖退出。
- Destructor 不驱动完整异步 Shutdown；仅在已安全关闭或没有在途访问的状态下执行最终 RAII 释放。初始化失败复用已启动领域的安全清理路径。

### APP04–05 帧与时间

普通外部驱动 tick，不把整个 update 变成协程。Begin Frame → 宿主事件处理（按需）→ Input snapshot（按需） → pre-update Game pump → Fixed N（每 Tick barrier）→ Variable → post-update safe point → Transform/Render extraction → Render submission → End/retirement。Game 不必等待 GPU；安全点不与冲突 Jobs 并发。World 独立 simulation_clock（tick_index, elapsed, accumulator, paused）；该 Clock 是 Fixed Tick accumulator 的唯一权威，Physics 消费 Fixed Tick 而不维护独立 accumulator。simulation_config fixed_delta=1/60、time_scale=1、max_fixed_steps=4，最大模拟帧 delta 默认 250ms。累加缩放后的模拟时间，最多 N 次固定步；实时模式丢弃剩余完整步，保留余量并记录；Server/Replay 可保留积压。插值 alpha=accumulator/fixed_delta（有积压时限制范围或禁用），仅 Render 不写回模拟。暂停不积累模拟时间；真实 timer 不受影响。Frame/Tick 输入规则见 input。
### APP06 多 World

无全局 current_world/World Manager；Application/业务显式拥有 world（例如 unique_ptr），多个 World 共享服务，不共享可变 registry/system/hierarchy/clock。首版顺序更新 World，内部 Jobs 并行。world_services 显式 jobs/runtime/reflection_generation/assets；world 本身为不可复制、不可移动且地址稳定的 Owner，提供 request_stop()/shutdown_async()（候选签名）；同步借用 world& / const world& 不延长寿命，不新增公共 world_owner 或默认 world_ref/world_view，依赖 context 必须活过 World drain。
### APP07 Executor

Game/Render 逻辑隔离，首版 Native 同主线程分阶段；CPU/Blocking/IO 独立执行环境。未来 Render Thread 不改变 World API；渲染端通过全量同步输入或有序增量取得已提交状态，不读 Logic 可变组件。队列有界，最新状态可合并，结构 journal 和 GPU 生命周期可靠，普通帧请求可跳过；具体容量及 resync 归 Render。
### APP08 Native/Web

外部驱动 tick；Native while(!stopped())，按需等待事件/限帧；Web 浏览器回调推进，不阻塞等 IO/GPU。Native/Web 共享领域 Tick 契约而非相同阻塞方式；宿主驱动与 Tick 分离。关闭沿 RL 生命周期推进至 Closed，Running 与 Idle 均可请求停止；Draining/Releasing 不是固定串行的 Worlds→Render→Services 阶段。Composition Root 按实际依赖协调各领域的 Stop Admission、Drain、Release，可交错推进并持续 pump 必要的 IO、Async、Jobs、Executor、GPU Completion 与 Audio Quiescence；每个领域负责自己的局部终态和资源释放条件。shutdown_async 若提供仅观察关闭完成，不由正在关闭的普通 Runtime root 自等待；外部宿主持续推进。统一 Tick 根据状态区分正常业务与关闭进展，停止普通 Gameplay/Physics/Render 接纳但保留必要宿主事件及清理。初始化如需异步设备创建，采用同类推进协议，具体 Granit API 待核实。
```cpp
class application { public:
 result<void> initialize(); // 同步可完成路径，异步初始化接口待核实
 void tick();
 void request_exit() noexcept;
 bool running() const noexcept;
 bool stopped() const noexcept;
 application_state state() const noexcept;
 engine_context& engine();
};
```
### APP09 扩展

组合优先，不建 Game/Editor/Server/Tool 基类树。run_application(game,argc,argv) 便利入口；用户 register_types(builder)、configure、initialize(app)、update(frame_context)、shutdown。不开放任意 barrier hook；Gameplay 主逻辑在 World System。Editor 可自行持有驱动。shutdown hook 具体前后阶段待实现明确。
### APP10 配置

engine_config execution/io/assets；application_config engine/frame/optional window/render/input。宿主窗口配置由 Gneiss 管理，SDL3 为主要 Backend，不完整包装 SDL3。Bootstrap config 不依赖未初始化 allocator/registry；默认→Project→User→CLI→Resolved；Runtime Settings 独立，首版不建全局配置热重载。
### APP11 装配与宿主边界

application/{application,application_config,engine_context,engine_config,frame_context,frame_clock,main_loop,lifecycle,input_routing,window_host,detail}。逻辑模块，物理构建见 BA01–15；不重建 Granit Window Backend；Gneiss 直接使用 SDL3，不建重复 RHI/Service Registry/World Manager；基础宿主适配归 infrastructure/platform，游戏 Input 归 function/input，Application 负责组合、帧驱动、生命周期及跨领域路由；原始 event adapter 归 infrastructure/platform，游戏动作转换归 function/input。允许 Runtime、Editor、Headless、Cooker 各自显式组合，不强制完整 Application。APP01–11 已确认方向，接口未编译，关闭状态机、窗口线程及 GPU completion 未验证。
