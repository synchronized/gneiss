<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# World 与 ECS

## 宿主帧与等待

由项目管理的 World 通过 `application::tick(delta)` 统一推进。宿主在运行第一个系统前确定参与本帧的
World 和已登记的等待。更新中创建的 World 从下一帧开始推进。系统向自身或兄弟 World
登记的等待都不会在本帧成功，调用 `poll()` 也不会推进时钟。

- `next_frame()` 在下一次有效帧完成，暂停模拟仍可收到帧通知。
- `next_fixed_step()` 等待后续包含固定步的更新。固定步按帧批量执行，系统之间不交付等待。
- `after_simulation(delay)` 按目标 World 的模拟时钟计算截止时间。暂停和丢弃的积压不计入。
- 停止 World 会取消未满足的等待，无需再产生一帧。其他 World 继续推进。

跨 World 示例见[宿主测试](../../tests/engine/application/application.cpp)。独立使用
`world_runtime::advance` 时，等待范围以该次调用入口为准。

## 实体与系统

[World](../../engine/include/gneiss/function/world/world_runtime.h) 使用固定的 EnTT 3.15.0 子模块。
包含 [scheduler.h](../../engine/include/gneiss/function/ecs/scheduler.h) 后，通过 `world.entities()` 在 Game 域配置。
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
5. 系统失败时检查 `world.faulted()` 和 `world.entities().last_failure()`。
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
