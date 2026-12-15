<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 实体访问与结构事务

[目标设计](README.md) · [World、实体与组件存储](world.md) · [系统调度、并行与故障排空](ecs-scheduler.md)

沿命令入队、结构窗口和事务提交追踪可见性。处理异常时，已发生的普通数据写入与尚未提交的结构修改要分开判断。

## 实体访问 (EA01–12)

EA01 删除 C++ game_object Facade；EA02 entity_id 为带 World Domain 的运行时身份；EA03 首版为 64 位强类型，EnTT native ID 私有；EA04 ID 不携带所有权或访问权限；Identity、Lifetime、Access、Synchronization 独立，借用不默认延长寿命或授予权限；EA05 ECS 数据通过授权 Context 访问；EA06 const 与 Access Declaration 表达读写；EA07 System 结构修改通过 Command Buffer；EA08 Structural Context 提供立即结构操作；EA09 Pending Token 与真实 ID 分离；EA10 持久地址与运行时 ID 分离；EA11 world 本身拥有状态；同步借用 world& / const world&，不默认新增 world_ref/world_view；scene_instance 非拥有视图独立遵守 Scene Runtime 生命周期；EA12 提供非拥有 entity_ref，访问仍受授权约束。

world 本身为地址稳定、不可复制移动的 Owner，独占 Registry、索引、Hierarchy、Scheduler、Scope、结构执行器。Scene Records 由 Scene Runtime Integration 按 World 生命周期管理。借用不延长寿命；ID 不跨 World 混用，不持久化；保留原有 generation 回绕防护要求，具体策略待验证。跨异步使用安全 World 身份并重新验证目标；entity_ref 不得绕过 World Domain 校验；具体借用表示及跨 World 操作 API 尚未冻结。Scripting 可提供 Lua 包装，但不能绕过授权。

## 结构阶段

普通组件数据立即读写，按 ES02–06 调度；结构修改延迟到 ES15 安全点。所有冲突 ECS 访问及 joined 子任务结束后，协调者创建 structural_context；不再接纳冲突访问，直至提交或清理完成。Context 不可跨挂起或执行范围保存。保留原 ES03 静态约束与动态检查；Unsafe Registry 访问必须显式授权，不能绕过结构限制。Editor、后台任务、同步 Signal 和领域回调也须遵守可见性。首版不强制独立 Access Gate 类、事务锁或事务队列；阶段状态及 Debug 检查可由 State/Scheduler 管理。无跨帧 Pending Tag。

## World 事务 (WT01–14)

WT01 原子复合结构请求；WT02 与普通 Command 共用执行入口；WT03 Builder/Request/Executor 分离；WT04 Builder 不访问 ECS；WT05 临时身份局部有效；WT06 执行时解析真实 ID；WT07 Builder 无候选 ECS 查询；WT08 安全点同步执行；WT09 不可逆提交前完成可能失败的准备；Commit 前重新验证身份、版本、权限、接纳及最终不变量；无失败提交不是 noexcept 的同义词；WT10 提前拒绝不支持的原子组合；WT11 接纳与执行结果分离；WT12 Ticket 观察结果；WT13 首版无嵌套事务；WT14 内部操作不可与外部命令交错。

```cpp
auto tx = ctx.commands().begin_transaction();
auto e = tx.create();
tx.emplace<transform>(e, desc);
auto submission = std::move(tx).submit();
// 先检查接纳结果。接纳成功后将 Ticket 交给后续观察者，本 System 不等待播放。
```

Builder 记录拥有参数；Request 排队；Executor 在 Structural Phase 验证并规划、准备、构建候选、解析引用、验证、无失败提交、清理。异步依赖准备在独占阶段之前；执行期间禁止挂起。新建失败逆序清理候选；现有组件更新须满足两阶段强保证；删除/销毁须满足无失败提交条件，否则提前拒绝。任意用户回调不属于原子事务支持范围。Ticket 不保活 ECS 借用；提交成功不等于执行成功；事务取消仅在不可逆提交前，取消与提交须有明确竞争结果；Ticket 等待取消不自动取消事务。Strong 指承诺范围内失败不改变权威可观察状态，Atomic Visibility 指普通消费者不见部分状态；Basic 允许合法部分修改，Compensation 不等于回滚。Admission、Prepare、Validate、Commit、Publish、Post-commit 为逻辑阶段，可合并实现；不承诺持久化或全局事务。候选实体不得通过 Query、Signal、索引、回调或 Ticket 泄漏；不复制整个 Registry，不新增跨帧 Pending Tag。System 不得等待依赖自身结束的安全点。Ticket 完成同步、取消竞争及结果映射寿命待细化。

## 命令缓冲 (CB01–16)

CB01 普通命令用类型擦除 Callable；CB02 事务用结构化操作；CB03 共享参数存储及身份解析；CB04 普通类型化命令不依赖 Meta；CB05 通用组件事务通过 Capability；CB06 Pending Token 具有 Batch 身份；CB07 禁止隐式跨 Batch；CB08 System/逻辑分片局部 Buffer；CB09 不绑定 Worker；CB10 稳定逻辑顺序；CB11 逐条验证执行；CB12 普通失败不回滚前序；CB13 事务不可交错；CB14 emplace/replace/remove 独立语义；CB15 拥有延迟参数；CB16 禁止无寿命保证的借用。

普通命令使用 move-only 擦除 Callable（Caors 实际能力待查）；不暴露可绕过 World 索引或结构约束的任意回调。事务记录 kind、target、component type、owned payload 及操作元数据；通过冻结 Catalog 查找 Adapter。普通命令可操作未反射组件；涉及领域索引/生命周期仍遵守 ES14。Pending Token = batch + index，Playback 映射真实 ID，失败创建的依赖命令拒绝；事务 token 不可外泄，成功结果才返回真实 ID。

合并顺序 Phase → 稳定拓扑 System 顺序 → 逻辑分片 → 局部序号；事务占一个位置。外部请求与局部 Buffer 共用最终执行序列，按 WRE11–14，先执行本窗口 System 结构请求，再按实际接纳序号执行截止点内的外部结构批次。截止点后的请求留给下一适用窗口。普通命令失败继续独立后续操作；不变量破坏停止执行；System 失败仍遵守 ES16。不得把确定性 Playback 等同于全游戏确定性。

## GC-A05 协调与验收

受控提交和直接写入遇到非法姿态时，按[物理步与姿态验证](physics.md)处理。
验收覆盖祖先 scale 修改、重挂、最终状态合法的多命令事务、直接 ECS 非法写入、失效后修复及事件清理。权威见 [物理步、查询与写回](physics.md)。

## A04.2 Coroutine 与 ECS Borrow 边界核对

本节重申 CC16、AS19 及 World Access 契约：未经明确寿命保证的 ECS Component 引用、迭代器、访问 Scope 或 Registry 借用不得跨越 `co_await`。跨挂起点保存运行时身份与拥有型数据；恢复后通过合法 World 执行域重新解析目标，并验证 World Admission、Entity Generation、Component 存在性及 Component Incarnation，并按操作核对 Description Revision 和 Request Generation。

仅当任务严格归属 World Scope，且其生命周期、访问权限与结构稳定性保证覆盖整个挂起区间时，才允许使用相应受约束借用；该例外不得推广为普通 Gameplay 协程的默认能力。恢复到合法 Executor 不自动恢复原有 ECS Access Grant，也不自动授予结构修改权限。

本节为现有契约的跨文档协调，不新增通用 Coroutine Borrow Framework。具体 Caors Awaiter/Spawn 行为及源码保证仍待上游核验。

## 结构窗口与外部批次

按 [World Request Endpoint](runtime-lifecycle.md) 的 WRE09–23 核对每个允许接纳外部结构请求的窗口。具体在哪些 Phase 设置窗口仍由执行计划决定。

1. 关闭本窗口的冲突访问，确认已进入的相关读写和子 Job 结束。按同一接纳同步边界确定本窗口外部批次，锁外执行。以提交被接纳的顺序为准，不以回调开始时间排序。
2. 稳定合并 System 局部输出，按序播放，再处理本批外部结构请求。两类来源中的事务都占各自序列中的一个位置。执行前再次验证目标，不沿用批次提取时的裸引用。
3. 截止点后提交的请求不得递归插入本批。Close 先赢则拒绝新请求。已提取但尚未开始的普通请求默认取消，已开始的按可取消边界处理。不可逆提交后如实报告结果。必要通知在锁外完成，不依赖下一次普通窗口。

**时序示例**　外部请求 E1 先进入队列，目标为组件实例 C1。当前 System 批次移除 C1 并安装 C2。随后执行 E1 时，即使实体与类型未变，也应拒绝对 C1 的过期写回。若 E2 在本窗口截止后到达，且 World 保持开放，它只能进入下一适用窗口。若关闭先发生，则按接纳结果分别拒绝或取消，已接纳 Ticket 只终结一次。

| 失败位置 | 本次处理 | 后续可见状态 |
|---|---|---|
| 普通命令目标失效 | 拒绝该项，依赖失败创建的 Pending Token 不能继续使用 | 已执行项保留，独立后续命令可继续。 |
| 原子事务准备或最终校验失败 | 逆序清理候选，终结事务 Ticket | 事务范围内无部分发布，不发成功事件。 |
| System 分片失败 | 阻止正常后继，排空在途工作，丢弃尚未播放的普通输出 | 不回滚直接写或此前提交，未执行 Ticket 明确结束。 |
| 已提交后发生故障 | 保留提交及成功 Ticket，按 FWE 记录已提交未发布事实 | 不依赖事件消费者释放资源，不向重建 World 自动重放。 |

候选构建中可能失败的分配、索引准备和清理记录登记都要有失败处理。验证记录登记失败时，本地拥有者仍能释放尚未移交的候选。若承诺的无失败提交被意外打破，应报告实际变更和不变量状态，必要时转 Faulted。不得按普通准备失败继续运行。

## 脚本恢复后的 ECS 访问

脚本任务在安全点恢复时，原 System 的访问授权不会随协程保存。读取现有组件代理时重验 World、Entity、组件实例和当前权限。参数类型与原来一致也不能替代实例校验。若调用者明确要求查询当前组件，可重新查询得到新实例。结构请求沿用 Command Buffer 或 World Request Endpoint，仍按窗口验证和提交。当前回调禁止等待必须由它返回后才能执行的事务。详见[Lua 调度、访问与关闭](scripting.md)。
