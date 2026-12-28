<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Caors 消费边界

[目标设计](README.md) · [注册代与领域反射](reflection.md) · [宿主、执行域与关闭](runtime-lifecycle.md) · [平台、构建与安装消费](platform-build.md)

用同一进程内的两个 World 检验注册身份、执行器与共享加载。每个 World 独立退出，基础运行时只保留一份。候选安装包可[独立核验](../engineering/checklists/reconstruction.md#独立核验-caors)，正式集成仍需检查联合消费。

## 交接条件

固定 Caors 与 Granit 实际消费的版本，核对来源、选项和最终链接结果。同一进程只能有一套兼容的 Caors 身份和运行时。

以下接入编号描述消费需求，历史审计只作线索。上游内部方案由上游维护。

| 场景 | 通过条件 |
|---|---|
| Headless World | 直接消费 Caors，未启用 Rendering 时无需 Granit、GPU SDK 或窗口。 |
| ECS 与协程 | 取消一个等待不影响共享 Producer；Scope 停止接纳后仍交付清理；恢复后重验 World、Entity 代次与组件身份。 |
| IO 与资产 | 两个 World 共用一次加载。关闭其中一个时另一个仍可完成，最后一次物理访问结束前不释放 backing。 |
| 反射与存档 | 原生身份与稳定类型身份分开。跨模块迁移失败不发布半成品，旧代回调与析构完成后才卸载。 |
| Emscripten | 在途外部操作跨宿主 Tick 完成，停止普通业务后仍有有限推进。验证主循环返回、无重复完成与安全释放。 |

运行时关闭见 [生命周期](runtime-lifecycle.md)，源代码迁移见 迁移设计。

## Identity / Meta / Reflection Generation

- GUID 为持久身份；原生 type_id 仅在 Runtime 身份域内使用。共享 DLL 类型按上游 declare_shared_type/bind_shared_type 契约在首次取得编号前绑定；私有类型不假定跨模块同名即同类型。
- 旧 instance/const_instance → any_ref/const_any_ref；any 为拥有值，make_any&lt;T&gt; 创建，make_any_ref 借用；value_ref 为属性/元素逻辑位置。不得跨帧保存 ECS 地址、getter 临时值或失效的容器借用。运行时 Inspector 重新定位宿主。
- 普通多态基类借用不会自动取得派生类型；由掌握具体类型的一方创建视图。保留 Gneiss component_adapter 的 validate/install/update/capture/remove/dependencies/resolve_references；不强制 ECS Component 继承反射基类。
- Gneiss 领域 Capability 通过 CAORS Contract 注册；不修改上游以引入 Asset/Scene 语义。按实际 Ops 检查读写权限、状态及代码寿命。

Project Host 管理项目 Reflection Generation，Application/Engine Context 显式组装并传递所需的代引用。整代包含 registry owner、plan set owner、导出的 schema 集合、领域 adapter/metadata 的同代视图及必要代码保活凭证。schema 集合的实际容器由宿主确定，不假定存在上游 schema_set_ref 类型。

发布顺序：注册基础与数学类型 → 注册 Gneiss 及项目类型 → freeze → 显式收集动态组件/资产 root 与所需操作 → 编译 Plan Set → 导出 Schema → 验证领域 adapter/Schema 一致性 → 整代发布。失败不替换旧代。所有借用必须由调用者保活所属注册代及宿主；旧代 Plan 不跨代执行。首版不任意热卸载 Gameplay DLL；Standalone Play 独立进程。当前 Gneiss main 尚未实现目标 DLL 机制，不能把目标当成现有功能。

## Data、Property Name 与 Prefab Override

稳定逻辑 Property Name 已确认：Meta 使用 string_name，Data 记录与路径使用拥有的名称。显示名、本地化标签、C++ 成员名与逻辑名称可独立；重命名持久逻辑名称必须显式 Schema/Path Migration。属性路径相对于目标根，不含对象地址；对象、组件、资产身份留在领域 Locator。可变序列持久路径使用元素 GUID；固定位置结构可使用下标；map key 与 tagged branch 按 Data 契约定位。

旧源码仍有 property_id 仅说明尚未迁移，不构成新设计任务。若需兼容旧存档，由历史类型/字段映射转换为逻辑名称；不恢复数字 ID API。是否交付旧存档转换工具待确认，不能默认上游支持。

使用 data::value、read_path、replace_path、diff、apply_patch、apply_patch_with_inverse、identified_sequence&lt;T&gt;。Data Patch 对不可变树提供新根与失败保留原树，不等于 World 或多文档事务。Prefab 保留 source node GUID、component instance GUID、target type GUID、逻辑路径及覆盖意图；使用 CAORS Patch 表达值操作。覆盖批次粒度待 GM03 验证；保留原覆盖顺序、独立冲突、子路径替换、rebase、removed/unresolved 记录。禁止将冲突静默删除。Undo 逆补丁只针对同次 output；多文档采用由 Editor 管理。

## Serialization / Schema-first Editor

Format 与 Schema 可独立消费；Native Plan 绑定冻结 Registry。按 root 明确 capture、construct、restore_into 等所需方向；选中的字段、构造、setter 与 Codec 能力在计划编译时检查。持久字段显式登记；不要假定旧 save/required 默认行为相同。自定义 codec、representation 与 use_capability 按上游 Plan 选择规则，不在 Gneiss 重建通用分派器。

Scene/Prefab/Asset 采用 schema-guided JSON；通用逻辑值交换可用自描述 JSON/MessagePack。文件版本、类型 Schema Version、Format Version、Importer Version 独立。保留历史 Schema 快照及版本清单。读取顺序：文件信封 → 源 Schema 解码 → 相邻类型/领域迁移及路径映射 → 目标验证 → Prefab/引用处理 → Native 构造候选 → 领域验证/事务提交。实际依赖加载可在逻辑值扫描后、对象激活前异步执行。原地 restore_into 在 setter 失败时可能部分写入；需要强保证时使用独立候选与明确提交，禁止宣称自动回滚外部副作用。文件原子替换由 IO 完成。

引用采用 identity_reference 与 plan.scan_references；普通 GUID 不等于引用。Asset GUID 是身份，URI 由 Gneiss 定位；Scene/Prefab 引用域与实例重映射由 Gneiss 管理。复杂复合地址使用领域记录/Codec，不强行压成单 GUID。自定义 Codec 必须声明可扫描引用字段或显式领域依赖入口；动态候选的不同引用形状不能假定上游自动扫描。禁止扫描任意 GUID 字符串或在 Codec 内阻塞加载。

离线 Editor 只持有 Schema、Value、Editor Metadata；运行时 Inspector 使用 Meta 借用与 Plan；两者共享逻辑名称/路径，不共享原生地址。Schema opaque 节点不能视为完整离线可编辑契约。未知字段、非有限浮点、精确数值、预算及确定性输出以所选 profile/Schema 为准；历史格式 golden fixtures 必须单独验证。

## Execution / Async / Jobs 与 IO

Application 按需持有 game/render manual executor、后台 pool（Native）、timer_service、async_runtime、Jobs scheduler。首版 Game/Render 同物理线程、逻辑阶段分离；Web 使用手动执行器，无阻塞等待。实际构造签名、容量与资源配置以公共头为准。executor_ref 非拥有，拒绝提交时按返回结果处理未消费工作；不得丢弃已接纳续体。Async task 冷启动，根任务由 scope 持有；外部 completion 由 producer 持有至实际终态。Jobs 是 noexcept 同步 CPU DAG，不等待 IO；通过 async_jobs 适配等待图完成。scratch 不跨 await、线程或节点。

World/Scene 子 scope 追踪自身任务；共享资产操作属于 AssetManager scope，取消一个等待者不取消其他等待者或实际 producer。IO/VFS 仍由 Gneiss 实现：libuv/native、浏览器 fetch/IDBFS 等后端通过 completion 接入；保活请求、buffer、producer，处理取消竞争、背压和关闭。共享不可变 buffer 按 backing 容量计费，slice 不重复计费。GPU/OS/第三方资源独立统计。AssetManager 保留 single-flight、依赖循环、版本竞争、缓存与发布资格；Importer 使用 Jobs，不迁入 CAORS。

帧顺序遵循 APP04–05、GI26/GI43：有限 poll → Fixed/Variable Update → 安全点 → Transform/Render extraction → Render submission → retirement。普通 update 不整体协程化；跨帧异步操作以状态机/完成通知采用，避免每帧重复启动。Native 仅在合法外部线程显式 help_until；Web 跨帧推进。ECS 先按显式业务依赖做稳定拓扑排序，再沿该序补访问冲突边，按执行段生成 Jobs DAG，不能以 Job 完成代替 World 结构修改安全点。

关闭：关闭业务接纳 → 请求 World/Asset scope 取消 → 持续驱动 game/render executor、IO producer、timer 与 Jobs → 等待各 scope 及外部回调终态 → 释放 World/资产与 GPU 租约（遵循 APP03 和 Render 退休）→ 关闭并排空执行设施 → 释放反射代、内存资源和代码。各阶段按依赖交错，不能先停掉清理所需执行器；取消请求不等于完成，不强制销毁运行帧。

## 执行设施与帧调度 EX01–18

- EX01 Application 持有进程级 game/render executor、后台执行设施、timer、async runtime、jobs、平台 IO。
- EX02 Project Host 持有 Reflection Generation、Project Scope、Asset Manager、VFS Namespace、World 等领域生命周期。
- EX03 execution_context 非拥有，显式注入，不使用全局 Service Locator。
- EX04 逻辑执行域与物理线程分离；首版 Game/Render 同线程，严格线程亲和服务另行约束。
- EX05 Frame Scheduler 编排平台事件/时间→有限 Game Poll→Fixed/Variable Update→World Commit→Render Prepare/Submit→Retirement。
- EX06 Game Executor 不等于 World 修改权限；结构变更经阶段安全点及领域命令。
- EX07 普通 System 同步 Update；跨帧操作状态机及 Scope Task，启动一次，不捕获跨 await 的组件借用。
- EX08 Application→Project→Asset/World→Scene Scope 树；对象级 Scope 按需。
- EX09 共享资产 Producer 属 Asset Scope，取消单个 waiter 不取消其他需求。
- EX10 Async 编排等待与组合，Jobs 同步 CPU DAG，不阻塞 IO；使用 Caors async_jobs 桥接。
- EX11 Application 统一线程资源配置；Async/Jobs 逻辑入口分离，物理池共享与优先策略待实际 API 和测试确定。
- EX12 正常帧有限 Poll，工作数量/时间预算为软预算，不抢占单个任务；关闭 Drain 不受正常帧预算阻断。
- EX13 单调真实时间用于 IO/timeout；Frame Time 与 Simulation Time 分离，暂停/Time Scale 不影响 IO。
- EX14 领域 Frame Awaitable：下一帧、下一固定步、模拟时间等待。APP04–05 与 EX14 的函数名均为候选，同一语义不重复实现。暂停与停止的验收见[Headless 启动与关闭验收](runtime-lifecycle.md)。
- EX15 Native/Web 非阻塞统一设计；Web 小粒度后台节点跨帧 pump，不阻塞等待；帧关键计算须有界。
- EX16 Frame/System/Job 三层调度，不把整帧编译为巨大 CPU DAG。
- EX17 显式 Close/Cancel/Drain：停止接纳→取消→交错推进 IO/Timer/Jobs/Executor→终态→释放领域对象及 GPU 退休→关闭执行设施；析构不强制销毁运行任务。
- EX18 Cancellation 与发布资格分离，owner/request generation 等拒绝过期结果。

## A04.1 Completion / Delivery / World Writeback 统一说明

本节协调 CAE、CI、AS、WRE 与 ECS Scheduler 契约，不新增 Caors 通用框架。

- `co_await` 不保证恢复到挂起前的物理线程或逻辑执行域；恢复行为由实际 Awaiter / Executor 契约决定。需要特定执行域时，调用方必须通过受控 Awaiter 或显式 Executor 切换请求合法恢复。恢复到 Game Executor 不等于取得 World 结构修改权限。
- 底层 Operation Completion、Waiter Completion Delivery 与领域状态 Apply 是不同阶段。Producer 报告实际终态；Caors Completion 负责按单消费者/共享契约交付观察结果；Gneiss 领域负责将拥有型结果投递到合法消费者。
- AssetManager 在其 Control Domain 管理 Entry、single-flight Operation、需求、版本候选及 Publish。Worker / IO / GPU 工作完成后提交候选结果；AssetManager 验证发布资格并发布 Current，或仅向仍合法的固定版本 Waiter 交付结果。
- World 写回不得由 Asset Worker、IO 回调或任意 Completion 回调直接执行。异步任务携带拥有型结果与稳定目标身份，经 World Request Endpoint / Mailbox 接纳；在 World 合法安全点重新验证 World 接纳状态、Entity Generation、Component 存在性与 Incarnation、Request Revision，再执行领域验证及提交。
- 取消 Waiter 不等于取消共享 Producer；取消请求不等于 Producer 终态；Producer 终态不等于通知已交付；通知交付不等于 World 写回已提交；Scope Drained 也不等于 Runtime Closed。
- Shutdown 关闭普通接纳后，仍须保留必要 Completion、Executor、Mailbox 清理及资源退休路径，直至已接纳工作、必要通知和清理完成。Coordinator 不得在其依赖的执行域内等待自身回调。

该流程的 Caors Awaiter / Spawn 具体 API、跨执行域恢复实现、Completion 并发保证及 Web 行为仍须以锁定源码和测试核验；本节是现行架构契约协调，不代表相关上游能力已实现。

## 接入验收

| ID | 阶段 | 验收条件 |
|---|---|---|
| CI01 | GM00 | 固定源码与依赖版本，旧头/target/调用点/格式清单；保留基线测试 |
| CI02 | GM01 | Windows/Linux/Web 安装消费、单 Runtime、GLM/CRT/异常一致；无重复基础实现 |
| CI03 | GM01/03 | Registry/Plan/Schema 整代发布、失败不替换、跨代拒绝、getter/setter、容器失效 |
| CI04 | GM02/03 | Schema 导出与离线读取、JSON/MessagePack golden、引用扫描、旧格式策略明确 |
| CI05 | GM03/08 | Property Name 路径、稳定元素身份、Patch inverse、Prefab 独立冲突及 rebase |
| CI06 | GM01/02 | 满队列、取消竞争、外部 producer drain、Web 无阻塞、共享等待者独立取消 |
| CI07 | GM03/04 | ECS DAG、Transform、GPU 采用及资源退休；失败保留旧有效状态 |
| CI08 | GM08 | 无 Gameplay DLL 的 Schema-first 编辑、独立 Play、跨文档事务 |
| CI09 | GM09 | Scene→Mesh/Texture→Jobs→Render→World 卸载完整链路；无悬空访问、泄漏及未完成回调 |

## 已确认：对象与注册代（OM / RG）

以下为现行契约，覆盖旧通用对象、注册及持久化方案；API 为设计草案。

| ID | 契约 |
|---|---|
| OM01 | 不要求统一 object/meta::object 基类；领域多态接口仍允许。 |
| OM02 | 删除通用 ref&lt;T&gt; 共享指针封装，普通共享所有权使用标准智能指针。 |
| OM03 | Asset 为普通原生类型，身份、版本、状态由 Manager 管理。 |
| OM04 | asset::ref 仅身份；handle 强驻留跟随最新版本；snapshot 固定不可变版本。 |
| OM05 | ECS 直接拥有原生组件，不默认间接存储；借用不得跨结构修改或 await。 |
| OM06 | 按需使用 caors::owned_object&lt;Base&gt;，独占多态并保留实际类型和销毁操作。 |
| OM07-A | 持久 component_record 使用 data::value，不持有原生组件。 |
| OM07-B | 复杂组件可使用独立类型化 Description 作为临时构造/更新参数。 |
| OM07-C | 简单组件默认 Description = Component，允许直接构造。 |
| OM08 | 作者数据与运行时对象分离，通过 Plan 构造/采集；不维护双重权威缓存。 |
| OM09 | 无全局 Object Manager，各领域 Owner 管理生命周期。 |
| OM10 | Asset Version 类型化创建、擦除共享控制块，正确销毁实际类型。 |
| OM11 | Asset 反射通过类型化操作表调用 Caors 公共借用 API，不依赖 detail。 |
| RG01 | Project Host 默认拥有注册代；同项目 World 共享，允许多个独立 Registry。 |
| RG02 | Registry、Plan、Schema、领域索引完整不可变发布。 |
| RG03 | Host 显式编排模块注册，不使用静态自动注册。 |
| RG04 | Registration Context 组合 Caors Builder 与领域入口，不重建 Meta。 |
| RG05 | Component Adapter 为类型级 Capability，不默认捕获具体 World；通过合法 Context 执行。Caors 仅提供通用 Contract，Gneiss 定义领域操作。 |
| RG06 | Catalog 从冻结 Registry 派生，不独立修改 Adapter。 |
| RG07 | Asset Type Capability 与 Importer/Loader Registry 分离。 |
| RG08 | 显式收集 Serialization Root，按需编译 Capture/Construct/Restore 操作。 |
| RG09 | Schema Catalog 可独立导出，支持无 Native Registry 的 Editor；Schema 验证不等于完整领域验证。Granit GPU Core 不强制依赖完整反射环境。 |
| RG10 | 首版运行时冻结，不支持任意动态注册或 Gameplay DLL 热卸载。 |
| RG11 | 领域 Owner 保活所属注册代及必要代码；禁止直接跨代混用 Plan。 |
| RG12 | 注册、编译、导出、验证全部成功才发布新代。 |

## CDI01–CDI16 已确认接入契约

- CDI01–04：复用 Caors data::value，不可变 Authoring Revision；进程内 hash 不用于持久化内容哈希；按业务选择 positional/identified。
- CDI05–09：复用 Patch/Diff/Inverse；Undo/Redo 属于领域事务；Prefab Override 不等同于 Patch；研究稳定 Anchor，缺失由领域解释，不静默降级。
- CDI10–13：复用 Plan Compiler，Registration Context 收集显式根；restore_into 不作为默认强事务；construct 准备独立 Native Description。
- CDI14–16：复用 scan_references 发现引用；Gneiss 决定依赖策略；运行期 type_id 不直接持久化。

## CDI17–36 已确认接入契约

- CDI17–19：复用 Value Ref；Editor 长期保存逻辑属性地址而非 ECS 借用；modify_copy 不等于领域强事务。
- CDI20–22：复用 Data Schema，保存历史快照；opaque 检查不等于完整领域验证。
- CDI23–26：复用 Record/Path Migration；完整 Prefab Override Migration 属于 Gneiss；自定义回调须保活代码及捕获资源。
- CDI27–30：Asset Ref 接入 Identity Reference；目标解析与寿命由领域负责；复合 Object Address 首版 Record/Codec，不压缩为单 GUID。
- CDI31–34：复用 Codec 与子计划委托，优先提供逻辑 Schema；扫描 unsupported 不等于无引用；复用格式资源限制。
- CDI35–36：优先研究现有格式 canonical encoding；Gneiss 决定 Build Key 输入及领域哈希语义。

## CAE01–24 已确认：Async / Execution 接入

通用设施责任见 上游能力与交接；本节保留 Gneiss 接入约束。
- CAE01–04：复用 lazy、move-only、单消费者 Task；共享加载不改变 Task；不可移动 payload 通过拥有句柄或稳定存储交付。
- CAE05–09：复用 shared_operation/completion_source；领域 Operation State 保留；waiter 取消不等于 producer 取消；实际合法终态后报告，不提前销毁 backend 使用的 source。
- CAE10–16：Application 单一 async_runtime，领域 scope tree；不默认每 World 独立 runtime；复用 scope；close/cancel/join 分离；外部生产者取消由领域负责；协调器不得 join 自身或祖先；区分 shared_operation 与 join_handle 的取消。
- CAE17–21：task<result&lt;T&gt;> 不覆盖全部异步失败；复用 executor_ref/continuation_permit；IO 通过 completion_source 交付，不在 loop 直接恢复业务协程；第三方 permit 沿用 JOB-020–021。
- CAE22–24：terminal/delivery/drain/storage release 分离；allocator/code 覆盖历史结果；按 CAE50–57 核验执行状态提前释放，不强制拆分分配。
具体异常禁用策略及执行器接入仍待验证。

## CAE25–44 已确认

- CAE25–28：复用 serial_executor；逻辑域不等于物理线程；Work Item 串行不等于协程独占；挂起后重新验证。
- CAE29–31：首版 Asset Control 绑定 Game Thread；同步 acquire 限定合法 Control Domain；后台同步接纳按需扩展。
- CAE32–34：复用 as_result，保留两层错误；无异常配置正常取消不得 fatal；按 CAE58–65 验收非抛出观察。
- CAE35–38：when_all 终态不等于成功；组合等待不隐式取消生产者；按 CAE66–72 验收动态同类型共享组合；timeout 不强制销毁在途任务。
- CAE39–44：Native/Web 共享业务语义；Web 有限推进；预算等待不循环 yield；reservation 唯一所有权；按 CAE73–82 验收单消费者外部 completion；高级扩展按门禁实施。

## CJI01–22 已确认

CJI01–08：复用 Jobs；默认 continue independent；新增可选 cancel remaining，属于 Run 提交配置；失败优先于取消，不强制终止已开始节点；失败处理后禁止新 Claim，不依赖 submit 返回后的句柄。
CJI09–15：复用 integration::await_job；观察不等于拥有；等待取消不取消 Graph；World Scope 排空不证明 Run 排空；领域从提交开始拥有 Run；研究显式 Scope owner；接纳失败不得遗失已启动 Graph。
CJI16–22：复用 Logger/Log Buffer/Trace；日志不是可靠终态通道；保持轻量 error；研究拥有型 error report；按测量扩展 profiling；不重复 Jobs Runtime/Profiler；与 JOB 计划协调。

## Logger 迁移

CDL01–40 见 上游能力与交接。保留静态 Channel 使用体验，退役重复通用日志服务，保留领域集成。

## 基础能力替换与保留条件

MG01 描述目标接口。公开类型和 ABI 边界变更须先解决与现行规则的差异。MG20–22 见[注册代](reflection.md)。

| 编号 | 目标约束 |
| --- | --- |
| MG01 | 公共 API 可直接暴露 Caors 公共类型。 |
| MG02 | 不建立统一 facade 或完整别名层。 |
| MG03 | 允许具有领域语义的类型、别名及组合对象。 |
| MG04 | Core 仅保留引擎特有设施。 |
| MG05 | 通用基础能力优先在 Caors 实现。 |
| MG06 | 只使用锁定版本实际提供的公共 API。 |
| MG07 | 首版必要缺失能力先在 Caors 实施验收。 |
| MG08 | 非必要高级能力不阻塞基础迁移。 |
| MG09 | 允许分批迁移，不长期维护双轨。 |
| MG10 | 删除旧模块前完成调用点迁移和语义覆盖验证。 |
| MG11 | Core 仅保留真正的引擎级基础设施，如必要的 frame_time、坐标约定；不建立跨领域统一 RID。 |
| MG12 | 类型归属按领域语义而非使用者数量。 |
| MG13 | 逻辑模块与物理库分离，沿用 FS07/08。 |
| MG14 | PUBLIC/PRIVATE 依据真实公开 API 与链接需求确定。 |
| MG15 | 各领域定义错误，统一 Caors 传播机制。 |
| MG16 | 保留底层错误并按需附加领域上下文。 |
| MG17 | 区分 Error、State、Cancellation、Publication Outcome。 |
| MG18-A | 按真实所有权迁移旧 ref，不机械替换。 |
| MG18-B | 普通对象优先使用 STL 所有权类型。 |
| MG18-C | Asset Ref、Handle、Snapshot 语义独立。 |
| MG18-D | 反射与继承正交。 |
| MG18-E | 需要保留具体类型的独占多态对象使用 Caors owned_object。 |
| MG19-A | 不建立统一领域 Handle 公共类型。 |
| MG19-B | 可复用引用计数、Slot Map、Generation 等机制。 |
| MG19-C | 不建立全局 Object Manager 或强制全局身份。 |
| MG23 | Meta/Data/Plan 关联迁移，Execution 可并行验证。 |
| MG24 | 开发期 Cooked/Runtime 格式不承诺兼容；不可重建 Authoring 数据及持久身份须有迁移或备份策略，优先离线转换。 |

## 错误、身份与资源边界

- GCM01: 直接使用 Caors Error / Result
- GCM02: 审计 Error 默认构造
- GCM03: 不直接复用旧整数编码
- GCM04: 映射保留失败含义
- GCM05: 按需领域 Error Category
- GCM06: 不建立巨型错误枚举
- GCM07: Result 显式失败分支
- GCM08: 可恢复无值操作优先 result&lt;void&gt;
- GCM09: Error 仅显式 ok()/failed()，Result bool 表示成功
- GCM10: 禁止机械文本替换
- GCM11: 复用 Caors GUID
- GCM12: 复用 Caors Type ID
- GCM13: 持久化 Type GUID 不自动改变
- GCM14: 建立 Legacy Type Identity Mapping
- GCM15: 显式处理内建 GUID 冲突
- GCM16: Type Identity 先于 Schema 迁移
- GCM17: 退役通用 ref
- GCM18: 普通共享所有权使用标准库
- GCM19: 领域所有权采用领域类型
- GCM20: 不提前移除销毁保护
- GCM21: RID 按领域替换
- GCM22: 不建立统一 ID 基类
- GCM23: 虚拟路径归属 VFS
- GCM24: UTF-8 优先审计上游
- GCM25: 帧时间归 Application / Simulation
- GCM26: 旧 Base Target 仅过渡
- GCM27: 消费者迁移后退役
- GCM28: 进入 Gneiss 实施阶段后，按已通过消费验收的 Caors 能力迁移。项目交接仍遵循 [F03](reconstruction.md)。

CCE49：result<T,E> 提供成员 ok()/failed()，保留 has_value() 和显式 bool（真为成功），移除 succeeded()；保留 caors::ok()/fail() 自由函数。Error 继续遵守 CCE45–48，无 bool。在实际 Pin 验证旧调用点和跨模块消费者。

## 内存与数学值

- GCM29: 不建立全局 Gneiss Memory Manager
- GCM30: Memory Resource 由宿主及领域显式装配
- GCM31: 不强制所有容器使用 Caors Containers
- GCM32: 不重复建立通用 Gneiss 容器类型
- GCM33: EnTT、Jolt、Granit 保留各自领域存储
- GCM34: Gneiss Math 基础类型直接迁移至 Caors
- GCM35: 不保留永久 gneiss::math 兼容层
- GCM36: GLM 版本及配置统一解析
- GCM37: 数学类型迁移与 Transform 行为重构分离
- GCM38: World Transform 不继续采用有损 TRS 组合
- GCM39: 数学值有效性与领域操作约束分离
- GCM40: Camera 领域状态归属 Gneiss Rendering
- GCM41: View / Projection 数学计算优先复用 Caors
- GCM42: AABB 替换前核验默认值及边界语义
- GCM43: 数学类型持久化 GUID 显式迁移
- GCM44: 保留逻辑分量顺序，不依赖原生内存布局

## 执行与诊断

- GCM45: Gneiss 直接复用 Caors Logger
- GCM46: 不保留重复通用 Log Service
- GCM47: Editor Console 作为日志消费者
- GCM48: 日志交付 Buffer 与 Editor 历史 Buffer 分离
- GCM49: 后台日志 Sink 不直接操作 Editor UI
- GCM50: 当前 Scheduler 按职责拆分迁移
- GCM51: 不建立永久旧 Scheduler 兼容层
- GCM52: 普通工作项优先使用 Executor
- GCM53: 静态 CPU 工作依赖优先使用 Jobs
- GCM54: 动态异步流程优先使用 Task
- GCM55: 外部操作通过受控 Completion 接入
- GCM56: 旧 Shared Operation 迁移至 Caors
- GCM57: 不绕过 Executor 直接恢复外部 Coroutine
- GCM58: 等待者取消与实际生产者寿命分离
- GCM59: Asset Single-flight 状态由 Gneiss 管理
- GCM60: 领域优先级与 Executor 调度策略分离
- GCM61: 保留后台工作接纳及资源限制需求
- GCM62: 审计延迟执行及通用 Timer 能力
- GCM63: 单调时钟 Timer 与 Simulation Timer 分离
- GCM64: Timer 不通过阻塞 Worker 实现
- GCM65: Application 装配 Caors 执行设施
- GCM66: 不强制整个 Application Update 协程化
- GCM67: Host Pump 采用有界推进
- GCM68: Shutdown 期间保留必要完成推进能力
- GCM69: 执行设施销毁晚于其实际消费者
- GCM70: Signal 替换前核验完整订阅契约
- GCM71: Signal、World Event、Mailbox 语义分离
- GCM72: World Event 具有明确发布阶段
- GCM73: World Event 继承结构事务及失败契约
- GCM74: 不建立全局 Event Bus
- GCM75: 领域事件具有明确所有者
- GCM76: 通用 Platform 能力优先复用 Caors
- GCM77: Window / Input 归属 Gneiss
- GCM78: Process / IPC 按实际消费者分类迁移

## 擦除值与借用边界

GCM79–100 的类型要求区分独占值、原生借用与位置访问。目标中的 `any` 只移动，复制需要显式克隆。`any_ref` 和 `const_any_ref` 借用左值及注册代，`value_ref` 拥有定位信息但借用宿主和注册代。旧 `meta::instance` 用法逐个判定读取或借用，禁止统一改成拥有型值。具体名称以交接版本核验。
