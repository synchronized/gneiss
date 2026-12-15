<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 宿主、执行域与关闭

[目标设计](README.md) · [World、实体与组件存储](world.md) · [资产需求、版本发布与关闭](asset-manager.md) · [区间读取与缓冲所有权](io.md)

从无窗口启动到最后一次回调，分别判断请求何时终结、等待者何时收到结果、目标何时允许写回，以及底层资源何时可以释放。

## 职责与约束

| ID | Accepted contract |
|---|---|
| RO01 | Runtime 生命周期划分为 Application、Project、World 三层 |
| RO02 | 上层依赖设施必须覆盖下层实际使用寿命 |
| RO03 | 不强制所有模块采用 Owner、State、View 三层结构 |
| RO04 | world 本身为不可移动 Owner（GC-A03） |
| RO05 | world 地址稳定且不可复制、不可移动 |
| RO06 | Application 首版直接作为拥有对象 |
| RO07 | Project Host 负责项目级生命周期 |
| RO08 | World 通过显式依赖绑定获取所需服务 |
| RO09 | 不提供沿父对象任意查找 Service 的访问链 |
| RO10 | 默认使用明确的独占所有权 |
| RO11 | 共享所有权仅用于具有实际共享保活需求的对象；公共 API 优先领域类型封装，不默认新增通用引用计数框架 |
| RO12 | Reflection Generation 保留不可变共享所有权 |
| RO13 | Ownership、Dependency、Retention 分别定义；子级不默认保活整个父级 Owner，禁止不可回收强所有权环；weak_ptr 不替代 Drain；Identity、Lifetime、Access、Synchronization 独立，保活不授予访问权限或线程安全；不建立通用 Runtime Lifetime Graph，Composition Root 管理服务级依赖，领域 Owner 管理局部寿命 |
| RO14 | 不依赖隐式成员析构顺序完成复杂关闭 |
| RO15 | 各生命周期层级具有逻辑 Async Scope |
| RO16 | Async Scope 不意味着独立线程池 |
| RO17 | 异步 Operation 与调用者等待请求的生命周期分离 |
| RO18 | 取消单个 World 请求不自动取消共享 Asset Operation |
| RO19 | 优先复用 Caors 的生命周期及异步基础设施 |
| RO20 | 不建立统一 Runtime Host 基类 |

## 所有权与装配

Application 直接拥有进程级执行设施（Jobs、Async、IO）及按需平台、Render、Audio 设施。Project Host 管理项目配置、Reflection Generation、AssetManager、VFS Mount Bindings 及项目 Scope。world 独占 Registry、Scheduler、Resource、Event 及 World Scope；Scene Records 由 Scene Runtime Integration 按 World 生命周期管理；领域 Owner 显式管理领域服务。Editor 可以拥有 world（例如 unique_ptr），不要求 Project 直接拥有所有 World，但必须保证依赖寿命。Headless 按需组装，不创建假设备。

B03-D01–03 Accepted：按领域选择直接拥有、内部 Record 或共享版本状态；不通过共享 World Owner 解决异步写回，Endpoint 可独立保活控制状态但不保活整个 World。Asset Version、Reflection Generation、GPU Record、Shared Completion、Render Snapshot 可按实际共享寿命采用共享所有权，具体实现不冻结。

Application 与 Project Host 首版不强制拆分 State/View；不需要统一基类。world 是 Owner；Scene Instance 是非拥有访问对象；entity_id 是 World 局部身份而非所有权。Asset Handle/Snapshot 保持资产系统既定保活语义。

## 依赖绑定与接口示意

```cpp
class world {
public:
    world(world&&) = delete;
    world(const world&) = delete;
    world& operator=(world&&) = delete;
    world& operator=(const world&) = delete;
};

struct world_services {
    // Explicit Jobs and Async Runtime dependencies.
    std::shared_ptr<const reflection_generation> reflection;
    asset::manager& assets;
};
```

示意签名，不是已验证 API。Copy/Move 由身份、地址稳定及所有权决定；不强制 Owner 可移动，共享保活对象复制不默认复制 Payload。world 始终不可移动；其他 Owner 在活跃 Run 和关闭期间禁止移动，详见 RL23。Application、Project Host 首版可采用不可复制、不可移动的拥有对象。模块仅接收必要依赖，不接收完整组合根作为 Service Locator。保留原架构的 Engine Context 作为组合设施的可能性，不将其变成通用查找入口。

B03-D04–08 Accepted：跨域转移、共享、并发读、并发写、跨域释放分别声明，不新增通用线程安全 Trait。最后共享引用可在任一允许释放的域消失；按领域选择直接析构、延迟析构或 Retirement。延迟清理必须可靠接纳（包括分配失败路径）并 Drain，保活 allocator、代码及执行设施至实际清理完成；不新增全局 Deferred Destruction Manager。

## 作用域与关闭约束

Application/Project/World 具有逻辑任务 Scope，Scheduler Run 独立管理其内部任务；共享执行设施，不为每层创建线程池。Scope 管理接纳、取消、在途跟踪、完成和 Drain。共享资产加载 Operation 归 Project/AssetManager，World 等待与 ECS 写回归 World；关闭单个 World 不自动取消其他消费者依赖的 Operation。GPU 上传遵守对应执行设施寿命。

初始化按依赖正序，关闭按实际依赖协调推进；保持必要 completion/executor 可用直至 drain 完成。不得以超时作为释放仍被访问内存的依据。E01-D10：禁止 Coordinator/Worker 循环等待、System 自依赖 Ticket 等待及阻塞必要 Executor/Backend progress；预算等待必须具有进展或失败策略。各领域保持必要完成及清理路径，不新增全局死锁检测框架。验收覆盖共享 Asset 独立取消、动态依赖环、预算耗尽、Jolt 实际完成、GPU observer 撤销与无帧 progress、Web Ready await、Admission 失败及循环等待；使用现有任务和受控调度/故障注入，测试超时不作为生产解决方案。详见原 Architecture AC13、Application 章节及 Scheduler SF01–SF22。

## 验证与未决问题

- 验证 world 不可移动，转移 unique_ptr 不改变对象地址，借用不延长寿命。
- 验证两个 World 共享资产加载，关闭其中一个不会破坏另一个的请求。
- 验证 World drain 完成前 Project/Application 依赖仍有效；无全局 Service Locator。
- 核对锁定 Caors Scope、Jobs、Async API 及 Granit 设备生命周期；未编译、未测试。
- Runtime Lifecycle 语义见下文；具体工厂、关闭握手、Service 绑定 API 待验证。
- 历史文档保留；如有未明确解决的冲突，停止相关实施并评审。

## 生命周期契约

| ID | Accepted contract |
|---|---|
| RL01 | C++ 对象生命周期与 Runtime 生命周期分离 |
| RL02 | 不强制所有 Owner 使用相同状态枚举 |
| RL03 | Lifecycle、Execution、Health 状态语义分离 |
| RL04 | 生命周期转换由对应 Coordinator 管理 |
| RL05 | Application 支持独立 Bootstrap |
| RL06 | Project 和 World 可以使用 Result Factory |
| RL07 | 不强制所有 Factory 异步化 |
| RL08 | 初始化完成前不发布正常可用 Runtime；Ready 仅表示承诺的启动条件满足，不要求全局空闲；初始化完成与 Stop 竞争时重新验证发布资格 |
| RL09 | 初始化失败复用必要的关闭及清理流程 |
| RL10 | 普通同步资源继续使用 RAII |
| RL11 | Shutdown 采用 Stop Admission、Drain、Release |
| RL12 | Stop 请求不代表 Shutdown 已经完成 |
| RL13 | 停止普通接纳后保留必要 Completion 和清理路径；普通业务、已接纳操作必要后续及 Cleanup 接纳语义分离，不要求三个公共接口；关闭与提交竞争明确接纳责任，已接纳操作必须有可达终态及清理路径，内部工作不得无限扩展业务范围 |
| RL14 | 依赖设施必须覆盖最后一个使用者的实际寿命 |
| RL15 | 允许独立领域交错推进 Shutdown |
| RL16 | 首版不建立通用 Shutdown DAG Framework |
| RL17 | Scope 不允许等待依赖自身结束的关闭操作 |
| RL18 | Lifecycle Coordinator 独立于被取消的业务 Scope；Coordinator 由 Composition Root 管理，各领域自行判断局部安全条件，不要求依赖系统全局空闲 |
| RL19 | Runtime 支持外部 Tick 驱动；Normal Tick 与 Shutdown Progress 语义分离，首版优先统一 Tick 入口，具体签名待核验 |
| RL20 | Web 平台不使用阻塞式 Shutdown |
| RL21 | Destructor 不负责驱动完整异步关闭 |
| RL22 | 不允许析构仍然存在在途访问的 State |
| RL23 | world 始终不可移动；其他 Owner 首版限制活跃 Run 和关闭期间移动 |
| RL24 | Timeout 不构成强制释放资源的授权；Observer Timeout、Diagnostic Deadline、宿主 Process Termination Policy 独立，不得以超时伪造安全条件 |

## 状态机

Lifecycle: Constructed → Initializing → Ready → Stopping → Draining → Releasing → Closed. 初始化失败或初始化中停止进入必要的清理路径，不发布 Ready 对象。Execution (Idle/Running) 与 Health (Healthy/Faulted) 独立；SF15–SF16 的 Faulted 语义保留，故障 World 不再正常运行。状态由 Coordinator 串行转换，不要求三个 atomic。Faulted 且 Idle 后允许受控诊断及关闭。已提交事务事件从候选转移至 World 待发布区域，独立于 Run 输出。Faulted 后不强制发布、不启动普通消费者；已发布事件不撤销。已提交 Ticket 仍为成功，必要 Completion、清理独立执行。Drain 后由 Owner/Coordinator 生成拥有型有界故障摘要（事务 ID、结果、事件类型及数量等），释放不再需要的 Payload，不保留 ECS 借用或无限保活资产；不向新 World 重放。不可逆 Commit 先完成再分类。

## 初始化与关闭示意

```cpp
// Conceptual API, not a locked Caors signature.
application app;
app.begin_initialize(config);
// Host drives app.tick() until ready or closed.
app.request_stop();
// Continue driving app.tick() until app.is_closed().
```

Application 自举不得依赖尚未建立的 Async Runtime。Project/World 可用同步 Result Factory 或异步 Factory；候选初始化成功并验证后才发布。失败时关闭接纳、取消并排空已启动工作、注销并排空回调、等待必要 GPU completion，最后 RAII 释放。原子发布不保证撤销磁盘缓存等外部副作用。

`request_stop()` 只发起关闭；`shutdown_async()`（候选命名）观察关闭完成，不能由依赖自身退出的任务等待。关闭普通业务入口但保留已接纳操作的必要后续步骤、完成通知、取消及资源释放路径。World 先排空 Scheduler Run、子 Job、Scope、回调及不可逆事务，再释放组件和领域服务；具体领域依赖顺序待细化。关闭期间继续推进必要宿主事件、Completion、Cancellation、Retirement；不启动普通 Gameplay、Physics Step、Render Frame。Project/AssetManager 与 IO、Jobs、Async 按实际依赖交错关闭，执行器必须保留到最后使用者结束。无需通用 Shutdown DAG。Lifecycle Coordinator 不属于被关闭的业务 Scope。

Desktop、Mobile、Web、Editor、Headless 由宿主驱动；Web 不阻塞主线程，页面直接关闭不保证异步清理完成，关键持久化不能仅依赖退出。

Destructor 只做安全的最终 RAII 释放；空对象、未启动异步工作的候选对象或已安全关闭对象可以析构。违反前置条件不得释放仍被访问的内存，Debug 报告契约错误，Release 进入明确不可恢复错误路径。除 world 外，允许移动的 Owner 在无活跃 Run 的 Ready 状态可移动，但仍须满足无 Owner 地址绑定的前提；活跃 Run/关闭期间禁止移动，移动赋值不得隐式销毁未关闭目标。

## 生命周期验收

验证初始化各阶段失败与停止竞争；未 Ready 不发布；关闭期间拒绝普通请求但继续 completion；Scope 自等待拒绝；World 故障不自动重试；Web 多 Tick 关闭；超时不释放在途存储；Owner 移动及析构前置条件。具体 Caors API、Granit 设备流程、完整历史冲突审计仍待验证。Async Scope 与 Operation Lifetime 见下节。

## 异步作用域和操作寿命

状态：Accepted / Pending Verification。

| ID | 契约 |
|---|---|
| AS01 | 区分 Task、Scope、Operation、Waiter、Executor |
| AS02 | Scope 管理任务生命周期，不决定所有被等待操作的所有权 |
| AS03 | 保留逻辑父子 Scope 层级 |
| AS04 | 父 Scope 关闭时协调子 Scope 关闭 |
| AS05 | Entity 和 Component Scope 按需创建 |
| AS06 | 不允许无生命周期所有者的业务 Task |
| AS07 | 允许由 Scope 管理的 Fire-and-forget |
| AS08 | 正常等待的子 Task 不强制独立注册 |
| AS09 | 复用 Caors Shared Completion |
| AS10 | 领域 Owner / Producer 负责 Operation 保活 |
| AS11 | 最后一个 Waiter 消失不代表 Operation 完成 |
| AS12 | 区分 Waiter、Operation、Scope Cancellation |
| AS13 | 无剩余需求时的 Operation 策略由领域决定 |
| AS14 | Cancellation Requested 不等于 Terminal |
| AS15 | Terminal 不等于 Storage Release |
| AS16 | 每个已接纳 Waiter 只完成一次 |
| AS17 | 不假设协程自动恢复到原执行域 |
| AS18 | 仅在实际需要时切换 Executor |
| AS19 | 不允许未经寿命保证的 ECS 借用跨 await |
| AS20 | World 异步写回必须重新验证身份及接纳状态 |
| AS21 | 使用 Request Revision 拒绝过期结果 |
| AS22 | Cancellation 与 Publication Eligibility 分离 |
| AS23 | Scope Drain 覆盖所有必要任务及完成清理；Close Admission、Cancel、Join、Drain、Release 语义分离，Drain 条件由领域定义；历史 Observer 不默认阻止执行设施关闭 |
| AS24 | Scope Drained 不等于 Runtime Closed |
| AS25 | 不重复实现 Caors 通用异步基础设施 |

## 作用域归属与接纳

Application → Project → AssetManager / World；Scene、Entity、Component 子 Scope 按需创建（Component 首版不默认创建）。逻辑父子关系不要求内存直接拥有。停止接纳与取消向下传播，完成向上汇总；兄弟 Scope 不相互取消。根任务由 Scope 或等价明确所有者跟踪，正常 await 的子任务由父任务保活。冷启动 Task 的接纳失败及所有权转移遵循实际 Caors 契约，不丢失协程帧。Fire-and-forget 仍受 Scope 管理。

## 共享操作与取消

普通 Task 不假定多消费者；复用 Caors Shared Completion。AssetManager 管理 single-flight、需求计数、依赖、发布版本和 Producer；IO/GPU 请求由对应领域保活，不引入通用 operation_base。World 取消仅取消自身 Waiter；无剩余需求（含依赖及预加载）时由资产领域决定取消或继续缓存。取消请求不等于终态，终态不等于通知交付或安全释放。完成与取消竞争仅允许每个已接纳 Waiter 一次终态交付；Producer 独立处理自身终态。恢复执行域由实际 Awaiter 契约决定，按需显式切换。

## World 写回与排空

异步任务携带拥有数据及稳定身份，不保存未经保证的组件引用跨 await。写回时验证 World 接纳状态、Entity generation、组件存在及请求版本；组件重建时亦不得让旧请求误匹配。取消仅为优化，发布资格独立验证。严格归属 World Scope 的内部任务可使用受寿命约束的借用。World Request Endpoint 的语义见本页「World 请求端点」；具体 API 待验证。

Drain 条件：普通接纳关闭、根任务结束、子 Scope 关闭、必要通知交付、外部回调和借用结束、依赖 Owner 的清理完成。不要求独立计数器。Scope Drained 后仍可能需要领域资源释放。优先复用 Caors；缺失的通用能力先在 Caors 补齐。

## A04.1 Completion / Delivery / Writeback 协调

异步流程必须区分 Operation Completion、Completion Delivery 与 World Apply。`co_await` 不承诺恢复原执行域；需要特定执行域时由实际 Awaiter / Executor 契约提供合法恢复。任何 Executor 恢复都不自动授予 World 访问或结构修改权限。

AssetManager 管理共享 Producer 与资产版本发布；World 只拥有自身 Waiter、请求及写回生命周期。完成结果以拥有型数据和稳定身份进入 World Request Endpoint，在安全点重新验证 World Admission、Entity Generation、Component 存在性 / Incarnation 与 Request Revision 后提交。Worker、IO 回调及普通 Completion 回调不得直接修改 ECS。

关闭时停止普通接纳，但保留必要 Completion、Executor 和清理路径，直至任务、交付、外部回调及依赖资源清理完成。Scope Drained 不等于 Runtime Closed。

## 异步验收

测试：父子取消及兄弟隔离、接纳失败所有权、共享 Operation 单个/全部 Waiter 取消、完成取消竞争、终态后延迟通知、跨执行域恢复、过期写回及组件重建、关闭期间写回拒绝、Scope Drain 后领域释放。实际 Caors API、并发保证及完整历史冲突审计待验证。

## World 请求端点

| ID | Accepted contract |
|---|---|
| WRE01 | Endpoint 只提供外部请求接纳能力 |
| WRE02 | Endpoint 不提供 ECS 数据访问 |
| WRE03 | Endpoint 不拥有 World State |
| WRE04 | Mailbox 具有独立共享寿命 |
| WRE05 | Mailbox 不反向引用 World State |
| WRE06 | Endpoint 支持跨线程及跨 await 保存 |
| WRE07 | 复用 Command 和 Transaction 请求表示 |
| WRE08 | 区分请求接纳与最终执行结果 |
| WRE09 | 首版采用短临界区同步及 Batch Drain |
| WRE10 | 不在 Mailbox 锁内执行请求或交付回调 |
| WRE11 | 外部请求具有明确的 Admission Boundary |
| WRE12 | 截止点后的请求进入下一适用窗口 |
| WRE13 | System 结构请求先于当前外部结构批次 |
| WRE14 | External Request 按实际接纳顺序执行 |
| WRE15 | Submit 与 Close 具有明确同步顺序 |
| WRE16 | 关闭时默认取消尚未执行的普通业务请求 |
| WRE17 | 已接纳的 Ticket 必须产生明确终态 |
| WRE18 | 旧 Endpoint 不允许访问新建 World |
| WRE19 | 异步写回仍需验证 Entity 及 Request Revision |
| WRE20 | Event 与 Structural Request 保留独立执行边界 |
| WRE21 | Mailbox 支持容量限制及接纳失败 |
| WRE22 | Submit 不阻塞等待队列空间 |
| WRE23 | Lifecycle Control 不依赖普通 Mailbox 接纳 |
| WRE24 | 不引入全局 World Registry 或通用 Weak Handle |

### Ownership and API

World State 与可复制 Endpoint 共享独立 Mailbox；Mailbox 不保存 World State 指针。旧 Endpoint 在 World 销毁后安全拒绝请求。复用拥有参数的 command_batch / transaction_request；事件可通过 emit 接纳。submit 返回接纳结果，事务必须提供执行 Ticket，普通批次按需观察，事件默认仅接纳结果。is_open 仅提示，不保证随后 submit 成功。

### Admission and execution

短临界区 mutex 保护接纳状态、序号及队列；提取批次后释放锁，锁内不执行用户代码或交付完成。System 结构请求按稳定 System/Partition/Local 顺序执行（普通命令与事务不拆队列），随后执行外部结构批次，按实际接纳序号。截止点后进入下一适用窗口。批次排序、重入及故障示例见[结构窗口与外部批次](ecs-access.md)。Event Inbox 独立发布边界。外部接纳顺序不保证跨运行确定性。容量不足返回 Queue Full，不等待空间，不静默丢弃已接纳事务。

### Close and writeback

Submit 与 Close 在同一同步边界线性化。关闭后拒绝新业务，默认取消未开始请求（含已提取批次），已开始操作安全结束或合法取消，不可逆提交必须完成。所有已接纳 Ticket 产生明确终态。清理路径独立于普通 Mailbox。释放 World 前清理请求负载；旧 Mailbox 不保活 World。写回验证 Entity generation、组件存在及实例身份、请求版本，防止组件重建后旧结果误匹配。

### Verification

测试 Submit/Close 竞争、截止点竞争、队列满、旧 Endpoint、关闭后残留 Endpoint、已提取请求取消、Ticket 单次完成、锁外回调重入、稳定合并及组件重建。Caors Queue/Completion API、内存布局、Revision 实现、编译及压力测试待验证。

## Caors Async 接入（CAE10–16、22–23）

首版 Application 单一 async_runtime，领域 scope tree；close/cancel/join 分离，协调器在目标 scope 外；外部 producer 由领域取消，实际终态后报告。Scope drain 不等于 executor drain 或历史结果释放，allocator/code 须覆盖最后观察者。

## CAE25–44 补充

无异常配置正常取消不得 fatal；timeout 等待实际清理；Web 有限推进；执行域挂起后重新验证。详细接入见 Caors Integration。

## CJI12–17 补充

关闭必须独立验证实际 Job Run 与必要清理；日志允许丢弃，不承担 Fault Report 或 Ticket 交付。

## N8.3-A04.8 Shutdown / Drain 跨领域协调

本节将 RL11–24、AC13、APP03/08、SF22、WRE15–17、GSR08–09/30/33、GFP14/20/22/35–38、GWP18–21 组合为跨领域执行契约；不新增全局 Shutdown DAG 或通用 Shutdown Manager。

### 协调模型

Composition Root / Lifecycle Coordinator 负责停止接纳、协调领域局部阶段及持续推进必要执行设施；领域 Owner 负责本领域的 Cancellation、Drain、Completion、Release 与故障终态。阶段按真实依赖交错推进，不采用固定的“先全部销毁 World、再全部销毁 Render、再销毁 Services”线性序列。依赖设施必须覆盖最后一个使用者及必要清理路径的实际寿命。

### 领域关闭责任

- Application / Host：停止新 Frame 与业务入口，继续驱动关闭状态机；Web 不阻塞等待。
- World / ECS：停止 World Admission，排空 Scheduler Run、结构事务、Mailbox、Scope、回调、借用及必要 Writeback；关闭 Endpoint 与提交竞争须明确接纳责任，拒绝新访问并排空已进入访问；残留控制状态不得拥有 World 或因地址复用连接新 World。组件析构所需服务、allocator、模块代码须保活；Teardown 不默认发布普通 Gameplay Destroy 事件链，但保留必要解除绑定及析构。World 不等待无关共享资源全局空闲。
- Asset：停止新需求接纳，处理 Waiter 与 Producer 的取消/终态/交付，排空 AssetManager 自有 Operation；共享 Operation 不因单个 World 关闭而被误取消。Project 关闭仅协调自有 World、项目 Operation 与服务，不默认关闭 Application 共享设施。
- Granit Render：停止新的 Render Frame/View 接纳；未提交 Recording 和 Acquired Image 必须走合法取消/清理；已接纳或可能在途的 Submission 由 Granit 跟踪到安全释放或合法移交。故障通知只结束结果等待。宿主按[宿主推进](granit-integration.md)保留独立于普通帧的清理路径。
- Presentation / Window：停止对应 Surface 的新 Acquire；合法结束 Acquired Image；按 GPU Completion 与 Presentation Release 两种条件退休 Swapchain Generation，再释放 Surface/Window。窗口局部故障或关闭不阻塞其他目标，也不关闭共享 Device。共享设备故障另按实际依赖处理。
- Script World：停止业务接纳，撤销旧等待者的恢复资格，解除外部回调入口。在 Game 安全点完成必要的协程与 VM 清理。清理不能要求已经关闭的实例执行下一次普通 Update。具体条件见[Lua 调度、访问与关闭](scripting.md)。
- Audio：关闭单个 World 只停止该 World 的播放并解除相应访问。停止整个设备时，不能依赖下一次普通混音回调处理停机命令。保留 Control 核对、外部 IO 和必要清理进度，见[音频播放与回收](audio.md)。
- Device：只有在所有领域不再提交或访问、Submission/Retirement 达到 Backend 安全终态后才执行最终销毁。Device Lost 不得伪装成成功完成，也不自动证明 Native Resource 可安全释放。
- Caors Execution / Async / Jobs：保持必要 Executor、Timer、Completion Delivery 与 Jobs Driver 可用，直到最后使用者 Drain；再按所有权关闭执行设施。Scope Drained、Run Terminal、Completion Delivered、Storage Released、Executor Stopped 是不同状态。

### 局部最终释放条件（E02-D06–10）

World/Project：无访问自身状态的在途工作；AssetManager：无访问 Manager 的 Producer/发布/回调，残留 Handle 安全关闭，Snapshot 独立保活实际依赖；VFS Provider：File/Operation 已结束或合法移交；IO：Native Operation 与 Callback 静默；Physics：Step/Jobs/Callback/Body 清理完成；Animation：姿态任务及提取借用结束；Script World：外部访问已解除，协程收尾及 VM 关闭完成，依赖覆盖最后一次析构；Audio：目标 Voice 不再被混音、解码或 IO 访问，独立持有的存储按实际依赖释放，设备销毁前确认回调静默；Surface/Swapchain：GPU 与 Presentation 安全条件；Device：实际使用及退休结束；Reflection Generation：实际依赖解除；Gameplay Module：无调用、恢复、析构、控制块或清理进入代码；Executor：必要工作结束或合法移交；Application：自有设施关闭责任完成。Closed 不要求所有曾创建对象消失。

### 故障与初始化失败

初始化失败沿已成功建立的依赖关系进入相同的局部清理协议；不发布半初始化对象。故障关闭保留诊断和必要清理路径，不自动恢复普通运行；不可逆 Commit 必须完成或进入明确故障终态。Timeout 不授权释放仍被访问的内存。Destructor 不负责驱动异步关闭。

### 验收

验证 World 与共享 Asset Operation、Scheduler Run 与 Completion Delivery、Render Recording 与 Submission、多个 Queue Completion、Acquired Image Cancel、Present 失败、Resize/Swapchain Generation 退休、单窗口关闭、Device Lost、初始化中止、Web 非阻塞推进及重复 Stop 请求；增加 Endpoint Close/交付竞争、残留 Snapshot/Handle、Unmount/Read、IO Cancel 后回调、模块析构保活、关闭超时与初始化 Stop 竞争。具体 Backend API、设备丢失后的 Native Resource 安全策略和平台测试仍待源码核验；目标契约不代表已实施。

## Headless 启动与关闭验收

本节把 RO、RL、AS、WRE 和 A04.8 放进同一次运行中验证。沿用现有 Coordinator 与宿主 Tick，不增加公共状态、独立关闭线程或第二套调度器。下表是测试安排，尚未执行。

### 最小运行路径

1. 宿主建立本次配置需要的 Jobs、Async、IO 与进度来源。无渲染配置不创建 Window、Surface、GPU 或 Audio Device，不依赖 Granit 轮询来处理平台事件、派发完成或驱动退出。验证构建依赖和运行时初始化两项，分别取证。
2. Project Host 准备同代 Registry、Plan、Schema 与代码寿命凭证，挂载测试 Provider，并用匹配的 Registry 与 Artifact 创建资产服务。先用可控 Memory 输入，再替换为真实后端。入口缺失、类型不符或初始化被停止时，检查候选对象未发布，已启动工作仍有清理路径。
3. 显式绑定两个独立 World A、B，共享同一项目服务。各自保留 Scope、Endpoint、模拟时钟和组件实例身份。在合法安全点提交拥有型结果。两者可独立暂停或停止。
4. 停止 A 时，B 仍可正常更新。项目关闭协调所有依赖该项目的 World，包括由 Editor 持有的 World，按实际访问解除依赖。其他项目仍在使用的 Application 服务继续运行。

### 停止后的进度来源

暂停只影响对应时钟。暂停模拟时，实际发生的宿主帧仍可驱动帧等待，固定步和模拟时间等待不因一次 poll 提前成功。停止对应 Scope 时，撤销尚未满足的业务等待并交付终态，不能等一个不会再发生的 Fixed Tick。已赢得完成竞争的结果仍需交付或清理，不能凭此重新开放普通业务。只关闭 A 不取消 B 的计时器。

宿主每次进入关闭路径时，处理已到达的外部事件与必要续体，推进取消、已开始的 Run、事务和领域清理，复核局部释放条件后交还控制权。普通帧队列已满也要保证必要通知有路可走。无进展时记录正在等待的来源与责任方。Native 等待事件须能被必要工作唤醒，Web 每轮限制实际工作量并返回浏览器，由宿主后续回调继续推进。停止绘制、暂停游戏、固定步为零或没有窗口均不取消此职责。页面被强制关闭仍无排空保证。

若最后一个回调必须由当前执行域交付，禁止在该执行域同步等待关闭。观测每轮耗时和最慢单次工作，单个不可切分调用也要测量。多轮推进本身不能证明无卡顿。

### 故障与竞争用例

| 场景 | 控制的时序 | 可观察结果 |
|---|---|---|
| 无设备启动 | 禁用渲染和音频设备，装入一份 CPU 资产，运行一次 World 更新后停止 | 记录链接闭包、设备创建次数、资产版本及更新次数。无假设备，无设备回调依赖。 |
| 初始化竞争 | 已启动 IO，暂停 Ready 发布，先请求 Stop，再放行结果 | 不发布 Ready，必要回调完成，建立过的资源各清理一次。 |
| 两个 World 共载 | A、B 同目标同一 attempt，读取期间关闭 A，再完成读取 | 一次 Producer，A 不写回，B 得到结果。A 解除全部自身访问后无需等待 B 释放资产。 |
| 完成先到 | A 的 Waiter 已成功，延迟通知，在通知前关闭 A | 不追加第二个取消终态。旧 Endpoint 拒绝写回，释放结果，B 不受影响。 |
| 队列已满 | 填满普通队列，再交付结果，同时请求停止 | 未接纳项有明确拒绝，已接纳 Ticket 各完成一次。清理不依赖普通队列空位。 |
| 批次已提取 | 在执行前关闭，再改为不可逆提交后关闭 | 前者取消并回收负载，后者完成提交或报告契约允许的故障。禁止半提交后重放。 |
| 暂停后退出 | 暂停模拟，挂起固定步等待，停止普通帧，重复 Stop | 无虚构帧或模拟步。等待可结束，重复请求不重复释放。 |
| 最后回调晚到 | 取消读取并卸载挂载，延迟底层回调到诊断期限之后 | 保留实际 Backing、文件与必要执行路径。超时只报告，回调静默后才解除相应依赖。 |
| 残留版本 | 持有 Handle 和旧 Snapshot 关闭 Manager，异域释放最后版本 | Handle 不能新取版本，旧数据可读，析构及预算归还各一次，未访问旧 Manager。 |
| Web 无画面 | 停止绘制，延迟浏览器完成事件，在关闭期间插入独立宿主事件 | 事件有机会运行，关闭跨轮推进，记录各轮耗时、回调顺序和最终释放依据。 |

先以可控完成源重放两种竞争顺序，再用 Native 实际 IO、Emscripten 浏览器单线程分别验证适用路径。记录项目、World、Entry、请求版本、接纳结果、终态、交付、写回和最后释放的关联证据。没有执行的组合单列。资产侧判定见 [资产关闭竞争与释放](asset-manager.md)。

## UI 局部关闭与应用退出

关闭单个 Document 仅停止该文档的新交互与任务，清理其焦点、指针捕获、编辑会话及订阅。平台回调或粘贴结果晚到时拒绝失效写入，仍须完成各自清理。关闭窗口时处理该窗口剩余事件与呈现依赖；共享字体、其他窗口和设备是否释放由实际使用决定。整体退出时先解除脚本与 UI 之间的访问关系。不要依赖下一次普通 UI 帧来释放任务与绘制资源。见[输入分配](input.md)、[文本编辑](text.md)和 [UI 发布](ui.md)。

## Editor 文档和 Play 的独立寿命

关闭一个作者文档时，使该次打开的编辑会话及 Preview 发布资格失效。后台工作已经拥有的快照按实际引用释放。若 Play 已捕获本次输入，关闭本地面板不应撤销它持有的构建输入。保存已经发生不可逆替换时，即使用户已关闭文档，也须由实际保存责任方完成记录或保留恢复依据。Play 退出与 RPC 连接断开分开处理，见[远端检查与断线](editor-runtime-rpc.md)。
