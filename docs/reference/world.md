<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# World 与 ECS

项目通过 `project_host::create_world` 创建并持有 `gneiss::world`，返回值为空表示拒绝创建。
借用只在宿主关闭完成前有效。独立 World 由调用方负责停止与排空。
[独立消费者](../../tests/engine/headers/consumer.cpp)覆盖启动、创建、推进、层级读取和关闭。

## 宿主帧与等待

由项目管理的 World 通过 `application::tick(delta)` 统一推进。宿主在运行第一个系统前确定参与本帧的
World 和已登记的等待。更新中创建的 World 从下一帧开始推进。系统向自身或兄弟 World
登记的等待都不会在本帧成功，调用 `poll()` 也不会推进时钟。

- `next_frame()` 在下一次有效帧完成，暂停模拟仍可收到帧通知。
- `next_fixed_step()` 等待后续包含固定步的更新。固定步按帧批量执行，系统之间不交付等待。
- `after_simulation(delay)` 按目标 World 的模拟时钟计算截止时间。暂停和丢弃的积压不计入。
- 停止 World 会取消未满足的等待，无需再产生一帧。其他 World 继续推进。

跨 World 示例见[宿主测试](../../tests/engine/application/application.cpp)。独立使用
`world::advance` 时，等待范围以该次调用入口为准。

## 实体与系统

[World](../../engine/include/gneiss/function/world/world.h) 使用固定的 EnTT 3.15.0 子模块。
在 Game 域按用途借用同一 World 的两个入口。两者共用实体身份、命令回放边界和停止流程，均不得在 World 销毁后继续访问。

| 入口 | 包含文件 | 适用操作 |
| --- | --- | --- |
| `world.entities()` | [entity_store.h](../../engine/include/gneiss/function/ecs/entity_store.h) | 创建和销毁实体、访问组件、重挂、提交结构事务、取得跨线程请求端点 |
| `world.systems()` | [scheduler.h](../../engine/include/gneiss/function/ecs/scheduler.h) | 注册系统、配置执行依赖、绑定服务和资源、选择工作池、查询失败原因 |

调用方迁移时，将原来通过 `entities()` 调用的 `add`、`after`、`provide`、`attach`、`use_workers`、
`last_failure` 和 `unpublished_events` 移至 `systems()`。场景查询、事务提交和层级读取继续传入
`entities()`。系统执行由 World 推进，系统内部通过声明的查询和命令访问数据。


[集成用例](../../tests/engine/scene/ecs.cpp) 可用以下命令单独复核。

```powershell
cmake --build build/foundation --config Release --target gneiss_ecs_test
ctest --test-dir build/foundation -C Release -R gneiss_ecs_test --output-on-failure --no-tests=error
```

1. 创建实体后用 `install` 安装值组件。保存身份用 `entity_id`，延迟替换还须保存 `version<T>` 返回的实例及修订。
   按值安装要求无异常移动构造和移动赋值。不可移动组件使用 `emplace<T>` 原位构造。借用只在当前同步回调有效，禁止保留裸引用。
2. 用 `provide<T>` 构造 World 资源，`attach` 借用活过 World 的服务，再用 `add<S>` 注册系统。
   `update` 参数通过 `query<T, const U>` 或显式 `system_context<T, const U>` 区分读写。
   未声明访问的系统独占执行。缺少绑定或依赖成环会在首轮执行前失败。
3. 默认顺序执行。原生宿主可通过 `use_workers` 共享 Caors 工作池，Worker 系统可指定分片大小。
   分片要求 const 更新函数、单个 Query、无服务或可写资源。系统自行保证捕获状态的并发安全。
   同一 World 内，使用 `service<T>` 的系统之间串行执行，包括 `service<const T>`。
   调度器不检查服务的线程归属。仅允许在 Game 域调用的服务须由 Game 系统访问。
   不支持线程的目标按相同逻辑分片顺序执行。
4. `application::tick` 执行各固定步及一次更新。每步和更新各有独立的结构窗口。
   `command_buffer&` 延迟修改结构，按系统拓扑序、分片和记录顺序执行。逐条检查 Ticket。
   `transaction` 支持批内新建、原位安装、批内父子连接和按版本替换或移除已有组件。
   同一个已有实例在一笔事务中只能修改一次。任一目标版本过期会撤销所有候选。
   事件在同类阶段的下一轮可见。
   `propagate` 成功后读取世界矩阵，脏节点及其后代在传播前读不到旧缓存。
5. 系统失败时检查 `world.faulted()` 和 `world.systems().last_failure()`。
   已执行的普通组件写入保留，未提交命令取消，故障 World 不自动重试。其他 World 继续运行。
   关闭时调度器按注册逆序调用系统的 `shutdown() noexcept`，随后释放组件和资源。
6. 在 Game 域调用 `world.request_stop()` 后，请求入口停止接纳，排队中的请求取消。
   若在组件访问或手动提交期间请求停止，当前借用退出、命令批完成提交或回滚后才释放组件。
   在此期间 `world.stopped()` 返回 false。若回调内同时请求关闭应用，回调返回后仍须继续
   调用 `application::poll()`，直至应用进入 `stopped`。

## 跨线程提交与资产写回

在 Game 域取得 `auto inbox = world.entities().requests()` 后，可以跨线程保存这个
[请求入口](../../engine/include/gneiss/function/ecs/endpoint.h)。它不保活 World，不能查询组件。
先向局部 `ecs::command_buffer` 记录操作并保存 Ticket，再调用 `inbox.submit(std::move(buffer))`。
返回 `accepted` 仅表示已经入队。返回 `full` 时缓冲仍归调用者，可以稍后重试。关闭后拒绝接纳，
未开始的请求取消。不要在当前 System 内等待自己的 Ticket。

结构队列最多容纳 256 批。每个结构窗口先取出外部批次，依次执行系统输出和已取出的请求；
播放期间新提交的请求进入下个窗口。独立的 `emit` 队列容纳 256 条事件，在 Update 结束时合并到系统事件之后。
延迟参数必须拥有引用的数据，负载析构函数应允许在取消线程执行。

通过 [组件能力](../../engine/include/gneiss/function/ecs/component.h) 为 Caors 类型登记
`component_adapter::describe<T>()`，在项目的 `reflection()->components` 中按稳定类型 ID 或本代原生类型 ID 查找。
持久化需显式开启，生成注册代时按描述类型编译计划。描述必须来自同一注册代。
`inspect` 读取运行组件，`capture` 读取作者描述。两种回调提供的 `const_any_ref` 都只在调用期间有效。

## 组件描述、激活与事务事件

默认描述与组件同型。需要分离作者字段和运行状态时，在首次使用组件前特化
`ecs::component_traits<T>`，并在 Caors 同一注册代登记组件和 `description` 指定的描述类型。
参考 [ECS 用例](../../tests/engine/scene/ecs.cpp)及[资产槽](../../engine/include/gneiss/function/asset/asset_binding.h)。

- 动态安装复制描述，播放时原位构造组件。`validate` 可拒绝无效输入，禁止发起 IO 或修改领域状态。
  `capture` 从当前组件生成描述。资产槽只采集逻辑引用。同一引用保留已有快照，变更引用时清空旧快照和错误，保留运行时变体。
- 自定义原子更新须明确声明 `atomic_update = true`。`prepare_update` 只读当前值，返回可为空的拥有型准备结果。
  `commit_update` 以无失败的 `noexcept` 操作接收准备值。准备失败时释放候选，已有组件保持原状。
- 需要激活的组件通过事务安装。只有能隔离副作用的实现才可声明 `isolated_activation = true`。
  所有更新准备好后依次调用 `activate`。对应的 `deactivate` 必须无失败，并能清理只完成部分激活的实例。
  失败或取消时按尝试顺序的逆序清理，正常移除、销毁及 World 关闭也会执行清理。
- `transaction::emit` 随事务记录事件。仅已提交事务的事件进入发布队列，顺序为系统普通事件、事务事件、
  外部事件。手动 `commit` 的事务在下一次 Update 结束时发布，再下一次 Update 才能读取。
  发布前 World 故障或关闭时，`unpublished_events()` 只保留丢弃的已提交事件总数，Ticket 维持成功。
  资源清理不能依赖事件消费者。

在所属项目的 Game 域安装 `asset_slot<T>` 后调用
[`load_slot(world, assets, id, source)`](../../engine/include/gneiss/function/asset/asset_binding.h)。
先检查 World 任务是否接纳，再从任务结果检查 `admitted`，最后核对 `completion.status()`。
每个成功启动的新选择都会清空旧快照并更换槽修订。提交时校验 World、实体、实例和修订。
已提交的加载失败会写入槽的 `failure`。邮箱拒绝时调用者可重新发起选择。

## 层级与姿态

包含 [hierarchy.h](../../engine/include/gneiss/function/transform/hierarchy.h) 和
[entity_store.h](../../engine/include/gneiss/function/ecs/entity_store.h)。
`gneiss::local_transform` 沿用 `caors::transform` 的组件和反射身份。
`gneiss::world_transform` 是完整的 `caors::mat4`，由父矩阵与局部姿态相乘得到。
把矩阵当成独立组件安装不会更新层级缓存。

以下用例在 Game 线程的结构边界调整父子关系，`world` 为项目持有的世界引用。

```cpp
auto& data = world.entities();
if (!data.reparent(child, parent, gneiss::reparent_mode::world))
    return false;
if (!data.propagate())
    return false;
auto state = gneiss::hierarchy::read(data, child);
return state && state->parent() == parent;
```

默认 `reparent_mode::local` 保留局部姿态。`world` 模式遇到不可逆父矩阵或无法用 TRS 表示的结果时拒绝重挂，
原关系和姿态保持不变。重挂和传播是两个操作，传播失败不撤销已经成功的重挂。

只查矩阵用 `data.matrix(id)`。同时需要父节点、有序子列表、矩阵和姿态修订时用 `hierarchy::read`。
该调用不推进模拟或隐式传播。实体失效、正在借用或路径上有未传播节点时返回空。
快照复制子列表，开销随直接子节点数增长。重挂后旧快照仍保留原关系，但不延长实体寿命。
