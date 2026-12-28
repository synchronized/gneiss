<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 系统调度、并行与故障排空

[目标设计](README.md) · [实体访问与结构事务](ecs-access.md) · [宿主、执行域与关闭](runtime-lifecycle.md)

从系统参数推导访问集合，再检查并行分片和结构窗口。故障发生后，已接纳的子任务仍需完成清理。

当前实现范围和测试入口见[World 与 ECS](../reference/world.md#world-与-ecs)及[重构检查](../engineering/checklists/reconstruction.md)。以下按完整目标列出验收条件。

## 已确认契约

| ID | 契约 |
|---|---|
| SA01 | 同时支持显式 Access Declaration 和参数自动推导 |
| SA02 | 两种声明统一转换为 Access Set |
| SA03 | 仅从明确支持的参数类型推导，不分析函数体 |
| SA04 | 使用 const 表达组件只读访问 |
| SA05 | Query 复用 EnTT 原生查询能力 |
| SA06 | Query 不建立独立 ECS Storage |
| SA07 | 支持多个 Query 参数 |
| SA08 | 合并访问声明，Write 覆盖 Read |
| SA09 | Command Buffer 不产生立即结构写权限 |
| SA10 | 参数分析在注册阶段完成 |
| SA11 | 参数推导不依赖 Meta |
| SA12 | 未知参数必须显式绑定或拒绝注册 |
| SA13 | 区分组件数据访问与成员关系访问 |

## 候选 API（签名待源码验证）

```cpp
void movement_system(query<transform, const velocity> entities,
                     frame_time time) {
    for (auto [entity, t, v] : entities.each()) {
        t.position += v.value * time.delta;
    }
}

using hierarchy_access = access_list<write<transform>, read<parent>>;
void hierarchy_system(system_context<hierarchy_access>& ctx) {
    auto view = ctx.view<transform, const parent>();
    // 随机访问父实体须受相同访问声明约束。
}
```

Query 是参数描述及 EnTT View 的薄包装；不重新实现查询算法。原生 View 的访问范围与寿命仍受 Context 约束，不允许借用逃逸、隐式创建 Storage、排序或结构修改。显式 unsafe 入口仍须遵守调度契约。首版在独占阶段预建必要 Storage/Group（ES04）。

## 访问归一化

| 参数 | 访问需求 |
|---|---|
| query&lt;transform&gt; | Component Write(transform) |
| query&lt;const transform&gt; | Component Read(transform) |
| system_context&lt;Access&gt; | Access 中声明的集合 |
| frame_time | 注入帧数据 |
| command_buffer& | 局部记录能力，无立即结构写权限 |
| 未知参数 | 显式绑定或拒绝注册 |

多个 Query 取并集，同一 domain/type 的 Write 覆盖 Read。Include/Exclude 依赖成员关系；Membership Read 与组件值访问分开表达。首版结构变更统一延迟；成员关系与值写入能否并行须验证 EnTT，未验证时保守处理。System 内部分片仍需独立保证无数据竞争。

## 执行计划接入

注册时分析参数 → Normalized Access Set → 显式 DAG 验环及稳定拓扑排序 → 按序补充访问冲突边 → System Execution Plan → Caors Job Graph。显式依赖表达业务顺序，冲突边不推断业务方向。计划缓存，不每帧重新分析参数。保留 ES07–ES16 的 Phase、Affinity、分片、失败及结构提交契约；未声明访问仍默认独占（ES02）。

## 待验证与验收

- 编译期测试 const 访问、多个 Query 合并、未知参数拒绝、显式 Context 权限。
- 验证 EnTT 原生 View/Group 类型、成员关系访问、Storage 预建及借用寿命。
- 验证读读兼容、写读/写写冲突、显式依赖优先、Command Buffer 不引入立即结构写权限。
- 验证 Caors Jobs 完成同步与 Structural Phase 边界。
- Service/Event 的具体存储及注入语义、具体执行计划数据布局、Graph 和 Frame Execution Data 尚未冻结。

未进行源码审计、编译或原型测试；示例不是已验证 API。

## System Parameter Contract（SIP01–SIP10）

状态：Accepted / Pending Verification。以下 API 为示意，不是已验证签名。

| ID | 契约 |
|---|---|
| SIP01 | 使用 System Parameter Traits 统一参数契约 |
| SIP02 | 参数负责声明访问需求、验证及绑定 |
| SIP03 | Scheduler 不直接依赖具体领域参数 |
| SIP04 | 参数分析不依赖 Meta |
| SIP05 | 注入参数的借用不得逃逸当前授权范围 |
| SIP06 | Resource 与 Service 分别定义 |
| SIP07 | Service 可以具有额外访问限制和线程归属 |
| SIP08 | 允许领域模块扩展自定义参数 |
| SIP09 | 自定义参数必须完整声明真实访问需求 |
| SIP10 | 不建立通用依赖注入容器 |

```cpp
template<class T> struct system_parameter_traits;

template<class... Components>
struct system_parameter_traits<query<Components...>> {
    static void declare_access(access_builder&);
    static result<void> validate(const system_validation_context&);
    static query<Components...> bind(system_execution_context&);
};
```

注册时收集并归一化访问集合，验证参数支持及绑定前提；执行时从本次执行环境绑定。动态前提在执行前重新检查。参数绑定不得扩大声明权限或隐式修改结构；失败不得调用 System。自定义 Traits 是受信任的扩展，不能仅凭类型系统证明其真实访问范围。

| 参数 | 来源与有效范围 | 首版范围 |
|---|---|---|
| query / system_context | 当前授权 ECS 访问 | 支持 |
| frame_time | Frame Execution Data，当前帧或 Tick | 支持 |
| command_buffer& | 当前 System 或逻辑分片的局部记录器 | 支持 |
| resource&lt;const T&gt; / resource&lt;T&gt; | World 资源，当前授权范围 | 支持，复用 EnTT Registry Context |
| service&lt;T&gt; | 领域 Owner，当前授权范围 | 基础支持，领域契约决定冲突与 Affinity |
| event_reader / event_writer | Event Channel / Buffer，当前授权阶段 | 待细化 |
| 自定义参数 | 领域 Traits | 支持扩展入口 |

Resource 表达共享数据，Service 表达具有行为及生命周期的领域设施。Service 的 const 不等于线程安全；共享服务遵守 ES02 跨 World 协调规则。参数不得逃逸到 detached task 或后续帧。System 实例本身可以长期存在。

```cpp
void character_system(query<transform, character_controller> entities,
                      physics_query physics, frame_time time);
```

physics_query 由领域 Traits 声明服务访问及线程归属，绑定受限查询能力，不要求 Scheduler 依赖 Physics。不支持任意未知类型自动注入。

验收：参数访问集合合并、未知参数拒绝、绑定失败不执行、领域 Affinity 冲突、局部 Command Buffer 绑定及借用寿命。Event 语义、具体 Service 绑定和错误接口仍待细化及源码验证。

## World Resource Storage（WR01–WR16）

状态：Accepted / Pending Verification。

| ID | 契约 |
|---|---|
| WR01 | Resource 表达 World 级共享数据 |
| WR02 | 默认每个 World 每种类型一个 Resource |
| WR03 | 复用 EnTT Registry Context 作为 Resource Storage |
| WR04 | 不重复实现通用 Resource 容器 |
| WR05 | Resource 参数是短期非拥有借用 |
| WR06 | 使用 const 表达 Resource 读写权限 |
| WR07 | Resource 与 Component 使用独立 Access Domain |
| WR08 | Resource 数据修改可以立即生效 |
| WR09 | Resource 存在性变化必须在安全点执行 |
| WR10 | 首版优先使用初始化阶段创建的稳定 Resource 集合 |
| WR11 | 区分必需 Resource 和可选 Resource |
| WR12 | 不隐式创建缺失 Resource |
| WR13 | 普通 Resource 不依赖 Meta |
| WR14 | Resource 不默认参与 World Serialization |
| WR15 | 不依赖 Registry Context 的隐式析构顺序 |
| WR16 | 复杂生命周期对象优先由领域 Service 管理 |

### 7.1 所有权与 API

world 独占 Registry，Registry Context 保存 Resource。System State 由 System 实例拥有；Service 由领域 Owner 管理。Frame Time 属于执行数据。无需独立 resource_storage。

```cpp
template<class T> class resource {
public:
    T& get() const noexcept;
    T* operator->() const noexcept;
    T& operator*() const noexcept;
private:
    T* value_;
};

void simulation_system(resource<simulation_state> state) {
    ++state->tick;
}
void physics_system(resource<const physics_settings> settings);
void debug_system(optional_resource<const debug_settings> settings);
```

以上签名为示意。Traits 在注册阶段声明 Resource Domain 的 Read/Write，绑定时从 Registry Context 查找，不隐式创建。必需资源缺失则拒绝执行计划或绑定；可选资源允许为空但仍声明访问。借用不得跨执行范围。

### 7.2 调度与生命周期

Access Key 包含 Domain 与 Type；同一 Resource 读读兼容、读写及写写冲突。Component 与 Resource 即使同类型也不因类型相同而冲突；实际共享底层对象的情况不得绕过访问声明。首版优先在初始化时创建稳定资源集合，运行时增加、删除、替换只能在独占安全点执行，且重新验证受影响计划和绑定前提。普通数据修改按声明立即生效。

```cpp
void initialize_world(structural_context& ctx) {
    ctx.emplace_resource<physics_settings>();
    ctx.emplace_resource<simulation_state>();
}
```

不依赖 Meta 或自动序列化；持久化通过显式 Serialization Root 或领域 Capability。关闭时先排空访问，再释放资源；不依赖 EnTT 容器析构顺序。复杂依赖关闭由领域 Owner 管理。

### 7.3 验收与待验证

- 验证锁定 EnTT 版本的 Context API、并发只读查找、资源地址稳定性和类型身份。
- 测试必需/可选资源绑定、const 权限、不同 Domain 同类型不误判冲突。
- 测试结构阶段资源变更、借用失效、计划重新验证、关闭后不再绑定。
- 验证无隐式资源创建、无默认序列化、显式依赖关闭顺序。
- 未进行源码审计或编译；Service Access 见本页「Service Access」。

## Service Access

| ID | 契约 |
|---|---|
| SV01 | Service 由对应领域 Owner 显式拥有 |
| SV02 | 不使用 Registry Context 统一拥有所有 Service |
| SV03 | Service 访问安全不由 const 单独决定 |
| SV04 | 优先使用领域定义的受限 Service 参数 |
| SV05 | 允许保守的完整 Service 访问入口 |
| SV06 | Service 参数通过 System Parameter Traits 声明访问需求 |
| SV07 | 复用统一 Access Set 和冲突分析机制 |
| SV08 | 首版优先使用粗粒度 Service Access |
| SV09 | 允许经过验证的细粒度 Access Region |
| SV10 | 区分 World Local、Concurrent、Owner Affine Service |
| SV11 | World Scheduler 不承担全局跨 World Service 调度 |
| SV12 | Service 访问身份需要区分实际实例 |
| SV13 | 异步请求不长期持有 System 访问权限 |
| SV14 | 异步结果通过合法访问入口写回 ECS |
| SV15 | 不建立全局 Service Locator 或通用 DI Container |
| SV16 | Scheduler 核心不依赖具体领域 Service |

### 8.1 所有权与参数

Application、Project Host、World 的领域 Owner 分别管理其服务及关闭。参数是授权范围内的借用，不拥有服务。优先采用 physics_query、physics_commands、physics_simulation 等受限接口；完整服务访问保守声明独占。const 不证明线程安全。

```cpp
template<> struct system_parameter_traits<physics_query> {
    static void declare_access(access_builder& b) {
        b.read_service<physics_world>();
    }
    // validate / bind
};
```

示例不是已验证的 Jolt 并发保证。只有领域确认查询可并行时才采用 Read；Simulation 使用 Write。记录命令不等于立即写服务。细粒度 region 必须证明互不冲突；完整访问与所有相关 region 冲突，不能仅靠不同 type key 判定独立。首版优先粗粒度。

### 8.2 实例与跨 World

World Local 由所属 Scheduler 协调；Concurrent Service 自身保证公开操作并发安全；Owner Affine Service 通过所属执行域或请求队列访问。World 内可隐式绑定实例；共享或多实例场景需要实际实例身份及 region。ES02 的跨 World 共享服务首版顺序协调仍适用于未证明并发安全的直接访问，不引入全局 Scheduler。

### 8.3 异步及绑定

提交请求的授权不延续到后台执行；请求拥有参数和结果，不跨挂起持有未受保护的 ECS 借用。首版 System 不强制协程化，可提交异步工作后结束本次执行；请求状态与实际 Admission 协调，防止非预期重复提交。Coroutine System 留后续研究。完成经领域 Endpoint 接纳，在合法安全点重新验证并通过 Command 或重新授权访问 ECS；主线程或 Game Executor 不等于安全点。结果顺序与过期策略由领域决定（E01-D01、D04–05）。领域 Traits 通过有限执行环境绑定服务；具体扩展绑定 API 尚未冻结，不建立通用 Locator。

### 8.4 验收与待验证

- 验证服务所有权、绑定失败、关闭及借用寿命。
- 测试读写冲突、完整访问与 region 冲突、不同实例隔离、跨 World 共享服务安全。
- 验证 affinity、异步参数拥有、完成后重新授权。
- Jolt、Granit 并发保证及具体绑定 API 待源码/原型验证。Event System 见本页「Event System」。

## Event System

| ID | 契约 |
|---|---|
| EV01 | Event、Signal、Command、Async Completion 分别定义 |
| EV02 | ECS Event 默认采用缓冲式发布 |
| EV03 | Event Writer 使用 System 或逻辑分片局部 Buffer |
| EV04 | Emit 不立即执行其他 System |
| EV05 | Event Reader 读取不可变已发布批次 |
| EV06 | 多个 Reader 可以读取同一批事件 |
| EV07 | 首版使用 Batch Reader，不实现持久消费游标 |
| EV08 | Event 具有明确的 Publication Point |
| EV09 | 区分 Read、Emit、Publish 访问语义 |
| EV10 | 多个局部 Event Writer 可以并行 |
| EV11 | Event Publication 不要求 World 结构独占权限 |
| EV12 | System Dependency 不隐式触发 Event Publication |
| EV13 | Event 合并采用确定性逻辑顺序 |
| EV14 | 普通 Event 不依赖 Meta |
| EV15 | World State 拥有 World Event Storage |
| EV16 | 外部事件通过线程安全入口接纳 |
| EV17 | 事务产生的成功事件仅在 Commit 后进入发布流程 |
| EV18 | Event 借用不得超出对应执行及批次寿命 |

### 9.1 参数与存储

Event 是广播事实，Signal 是同步通知，Command 是操作请求，Async Completion 是操作结果。禁止以同步回调绕过 Scheduler。以下 API 为候选签名：

```cpp
template<class E> class event_writer {
public:
    void emit(E event);
    template<class... Args> void emplace(Args&&... args);
};
template<class E> class event_reader {
public:
    auto begin() const;
    auto end() const;
    bool empty() const noexcept;
    size_t size() const noexcept;
private:
    std::span<const E> events_;
};
```

World State 拥有 Channel；Writer 持有局部拥有型数据，Reader 借用已发布不可变批次。多个 Reader 不竞争消费；不保证低频 Reader 接收全部历史。事件内 Entity ID 需重新验证；禁止逃逸组件借用。优先审计 Caors 既有 Event 能力。

### 9.2 发布与调度

Read/Read、Emit/Emit、Read/Emit 兼容；Publish 等待目标批次 Writer 完成，并确保旧 Reader 借用不失效。首版优先 Phase 发布点，未来可细化为 DAG 节点。普通 before/after 不隐式发布。按 Publication Point、稳定 System 顺序、逻辑分片、局部序号合并，不按 Worker 完成顺序。发布不要求 ECS 结构独占。外部 Inbox 线程安全接纳，关闭后拒绝新请求；接纳截止点待定。事务事件仅在成功提交后进入合法发布流程，失败丢弃候选事件，诊断走结果通道。

### 9.3 范围与验收

首版不支持持久日志、消费游标、可靠重传、全局 Event Bus、自动序列化、Replay、事件动态启动 System 或同步 ECS 回调。批次保留窗口、重复执行语义、空批次、回收及失败阶段的事件处置尚待细化，不隐式承诺 exactly-once。

验收：并行 Writer 确定性合并；多个 Reader 读取同一批次；发布前不可见、发布后可见；普通依赖不触发发布；旧借用不失效；事务失败无成功事件；外部接纳及关闭；无 Meta 依赖。Execution Plan 算法见本页「System Execution Plan」。

## System Execution Plan

| ID | 契约 |
|---|---|
| EP01 | Execution Plan、Job Graph、Frame Execution Data 分离 |
| EP02 | Execution Plan 长期缓存且发布后不可变 |
| EP03 | 先构建显式业务依赖 DAG |
| EP04 | 显式依赖必须进行循环检测 |
| EP05 | 使用稳定拓扑排序确定冲突边方向 |
| EP06 | 访问冲突不推断业务执行方向 |
| EP07 | 首版采用两两访问冲突比较 |
| EP08 | 后续允许 Access History 等算法优化 |
| EP09 | Exclusive System 与其他 World System 互斥 |
| EP10 | Exclusive Access 不自动授予结构修改权限 |
| EP11 | Phase 是执行边界，Group 仅为组织标签 |
| EP12 | Affinity 与 Access Policy 正交 |
| EP13 | 首版使用保守的 Worker / Game 分段执行 |
| EP14 | 不允许 Worker 阻塞等待 Game Executor |
| EP15 | Execution Plan 不保存单次执行数据 |
| EP16 | 计划配置变化时在安全点重新构建 |
| EP17 | 候选 Plan 验证成功后才能发布 |
| EP18 | Entity 数量及分片变化不导致逻辑 Plan 失效 |

### 10.1 构建算法

收集注册信息，规范化 Access Set 并解析服务身份；建立显式 before/after DAG，检测循环，使用稳定注册顺序作为拓扑排序的平局规则。按拓扑序两两比较，存在冲突时只添加从前向后的边，去重。显式依赖与 Phase 边界必须兼容；不可满足的配置拒绝发布。冲突判定遵守 SA、WR、SV、EV 语义，不能将 Event Emit 简单视为共享 Write。Exclusive 与同 World 其他 System 互斥，但不授予结构权限。首版允许冗余边，不要求传递约简。Access History 可作为后续普通读写优化，不直接替代特殊冲突规则。

```cpp
// 概念算法，非 Caors API
for (size_t i = 0; i < stable_order.size(); ++i) {
    for (size_t j = i + 1; j < stable_order.size(); ++j) {
        if (conflicts(stable_order[i], stable_order[j]))
            add_edge(stable_order[i], stable_order[j]);
    }
}
```

### 10.2 执行分段与数据

Phase 为真实边界，Group 不产生隐式 Barrier。按稳定拓扑序划分连续 Worker DAG 与 Game Affinity 段，由协调者观察完成并推进下一段；Boundary Operations 处理配置的结构提交、事件发布等。保守分段允许额外同步，不依赖尚未验收的 Multi Executor Graph。Worker 不阻塞等待 Game。

候选布局：system_plan_node 保存 system_index、access_set、affinity、policy、前驱和后继；phase_execution_plan 保存 phase_id、nodes、segments、boundary；system_execution_plan 保存 revision 与 phases。Plan 不保存 Query、组件借用、帧时间、实体数量、局部命令/事件 Buffer。具体 Graph 和 Frame Execution Data 后续细化。

### 10.3 失效与验收

System 增删、访问声明、显式依赖、Phase、Affinity、发布配置及影响访问身份的服务绑定变化触发安全点重建；Resource 存在性变化重新验证绑定。候选失败不发布；旧计划只有在其绑定仍有效时才可继续使用。实体数量、数据值、帧时间和分片变化不触发逻辑 Plan 重建。

验收：显式环拒绝；反向显式依赖不因冲突边形成环；读读可并行、读写及写写有序；无关 Group 不增加屏障；Exclusive 不获得结构权限；Event 发布边界正确；Game 分段无 Worker 阻塞等待；配置变更候选失败不发布；实体数量变化不重建逻辑 Plan。Frame Execution Data、Graph 复用与分片遵循下节 FE01–20；具体实现及性能待验证。

## Frame Execution Data 与 Job Graph

| ID | 契约 |
|---|---|
| FE01 | 每次 Scheduler Run 拥有独立执行数据 |
| FE02 | Frame Execution Data 与长期 Execution Plan 分离 |
| FE03 | 可复用 Graph 不捕获单次执行数据 |
| FE04 | 通过 Run Binding 绑定当前执行环境 |
| FE05 | 执行数据寿命覆盖任务及必要完成清理 |
| FE06 | 每个逻辑分片拥有独立 Command 和 Event Buffer |
| FE07 | System 内部并行必须显式声明 |
| FE08 | 支持普通 Update、Parallel Each、Build Jobs |
| FE09 | 首版采用 Entity List 分片正确性基线 |
| FE10 | 后续允许 Native Storage Range 优化 |
| FE11 | 分片数量与 Worker Thread 数量解耦 |
| FE12 | Parallel Each 默认限制跨分片共享写入 |
| FE13 | 复杂内部依赖通过 Build Jobs 表达 |
| FE14 | 首版不强制实现通用 Reduction Framework |
| FE15 | 查询及分片准备必须尊重结构提交边界 |
| FE16 | 首版允许按 Segment 重新构建 Job Graph |
| FE17 | Graph 复用必须验证计算拓扑兼容 |
| FE18 | System 后继等待全部内部任务完成 |
| FE19 | System End 不隐式执行 Command 或发布 Event |
| FE20 | 不允许 Worker 阻塞等待内部子 Job |

### 11.1 所有权与绑定

scheduler_run 持有不可变 Plan、frame_execution_data、当前 Segment、Job Run Handle 与完成状态。Run Data 保存 World 借用、时间、revision、System/Partition 执行数据、scratch 与诊断。分片各自拥有命令、事件、临时数据及执行结果；提交前分配或使用地址稳定存储，禁止并发扩容导致借用失效。共享 scratch 和诊断需分片隔离或同步。Run 可对应 Frame、Fixed Tick 或其他执行批次；名称尚未冻结。World 与 Run Data 保活至全部任务、完成交付及必要清理结束，不能仅依据 Terminal 状态释放。

缓存 Graph 仅捕获稳定索引、不可变描述与函数，不捕获当前 Query、组件指针、时间或 Run Data。通过 Caors 实际 Run Binding 绑定当前执行数据；接口待验证。

### 11.2 并行模型

普通 Update 为单逻辑 Job；Parallel Each 显式选择，首版收集 EnTT 查询匹配的 Entity ID 并按逻辑区间划分；Build Jobs 表达复杂内部 DAG。分片策略候选 grain_size、min_parallel_count、max_partitions；空查询不产生实体计算 Job，仍须满足 System 完成语义。固定逻辑分片顺序，不绑定 Worker。Native Storage Range 为后续优化，需验证过滤、Tag、Tombstone 和 Storage 布局。

Parallel Each 仅直接修改当前实体授权组件；共享只读数据允许，禁止无同步共享 Resource/System State 写入及随机跨分片写入。随机读取不得与其他分片写入冲突；Service 遵守领域契约。局部结果可通过 Build Jobs 的 Reduce 节点合并；确定性浮点结果还需固定划分与归并顺序。不允许未 Join 任务持有 ECS 借用。

### 11.3 Graph 构建与完成

首版缓存逻辑 Plan，按 Segment 构建 Graph。查询及分片准备在相关 Structural Commit 后；依赖前置计算数据的拓扑须在依赖满足后构建或设置 Segment 边界。后续缓存键候选为 plan_revision、segment_id、topology_signature；仅实体数量相同不足以证明拓扑兼容。动态 Graph 依赖 Caors 能力验收。

System Begin/End 为逻辑边界，简单 Update 可合并为单节点。End 通过依赖边在全部内部 Job 结束后就绪，归并结果、汇总状态、移交局部 Buffer 并清理；不隐式播放命令或发布事件。后继等待整个 System 完成，Worker 不阻塞等待子 Job。

### 11.4 验收与未决项

验收：跨 Run 不引用旧数据；空查询完成；分片覆盖无重叠；分片输出确定性归并；结构提交后查询包含新实体；内部 DAG 完成后才运行后继；Run Data 保活至清理结束；拓扑变化不误复用 Graph。Graph Cache 和性能需单独验收。Scheduler Failure Handling 见本页「Scheduler Failure Handling」。

## Scheduler Failure Handling

| ID | 契约 |
|---|---|
| SF01 | 区分业务失败、执行失败及不变量破坏 |
| SF02 | System 支持 void 和 Caors Result 返回类型 |
| SF03 | 普通 System 不提供事务原子性 |
| SF04 | 首版采用 Fail Fast + Drain |
| SF05 | 不强制终止正在运行的 Worker |
| SF06 | 失败后不启动后续正常 Phase |
| SF07 | 清理与完成通知不因取消而被跳过 |
| SF08 | 不自动回滚已修改的 Component 数据 |
| SF09 | 不回滚已经完成的结构提交 |
| SF10 | 丢弃失败 Run 尚未播放的 System Command |
| SF11 | 未执行事务必须完成失败或取消通知 |
| SF12 | 丢弃失败 Run 尚未发布的普通 System Event |
| SF13 | 不撤销已发布 Event |
| SF14 | Scheduler Failure 使用独立结果及诊断通道 |
| SF15 | 执行失败默认使 World 进入 Faulted 状态 |
| SF16 | Faulted World 不自动继续执行 |
| SF17 | 首版不支持 Frame 或 System 自动重试 |
| SF18 | World 局部故障默认不影响其他 World |
| SF19 | 共享设施故障允许提升至上层 Owner |
| SF20 | 复用 Caors Jobs 的取消与完成机制 |
| SF21 | 区分正常完成、主动取消和执行失败 |
| SF22 | Shutdown 必须等待在途访问及必要清理结束 |

### 12.1 失败分类与传播

业务失败由 System 自行处理；普通 Command 失败由 Structural Executor 处理；Transaction 失败由 Transaction Executor 按契约清理。System 支持 void 或 Caors 实际 Result&lt;void&gt;；启用异常时在执行边界捕获可处理异常。严重不变量破坏交由上层 Owner，不能假定可恢复。

Fail Fast + Drain：记录首个观察到的失败及附加错误，请求停止尚未启动的普通任务，允许已运行任务完成或协作取消；清理及完成交付不可跳过。禁止启动后续正常 Phase。Gneiss 负责领域失败归属，Caors 负责 Job 状态、取消及完成。

### 12.2 输出与状态

普通 System、分片及 Frame 不具备事务保证；已写入数据及已完成结构提交不回滚。丢弃当前失败 Run 尚未播放的 System Command 和尚未发布的普通 System Event；未执行事务 Ticket 必须终结。外部请求不得静默删除，需明确失败或取消。已提交事务事件从候选转移至 World 待发布区域，独立于 Run 输出。Faulted 后不强制发布、不启动普通消费者；已发布事件不撤销。已提交 Ticket 仍为成功，必要 Completion、清理独立执行。Drain 后由 Owner/Coordinator 生成拥有型有界故障摘要（事务 ID、结果、事件类型及数量等），释放不再需要的 Payload，不保留 ECS 借用或无限保活资产；不向新 World 重放。不可逆 Commit 先完成再分类。

World 默认进入 Faulted，拒绝正常 Run 和普通结构请求；Drain 后仅允许安全诊断及关闭。首版不支持清除错误后继续或自动重试；上层可从有效快照或重新加载重建 World。局部故障不默认影响其他 World，共享设施故障可升级。生命周期遵循 Runtime Lifecycle 设计。

### 12.3 关闭与验收

正常暂停优先在 Run Boundary；Shutdown 可协作取消，但不可逆 Commit 必须完成。等待所有借用、任务、完成交付和必要清理，禁止 Coordinator 阻塞等待自身回调。诊断包含 System、Phase、可选 Partition、错误及附加错误；实际类型及接口待验证。

验收：分片失败后不启动后续正常阶段；在途任务及清理安全结束；未播放输出丢弃且 Ticket 终结；已提交事务不回滚；Faulted World 拒绝新 Run；局部故障隔离；主动取消与失败可区分。性能及完整历史冲突审计仍待验证。

## Faulted World Events（已确认）

| ID | 契约 |
|---|---|
| FWE01 | Transaction Commit 与 Event Publication 分离 |
| FWE02 | 未提交候选事件随事务清理 |
| FWE03 | 失败 Run 未发布普通事件丢弃 |
| FWE04 | 已提交事务事件独立于 Run 输出 |
| FWE05 | Faulted 不撤销已提交事务 |
| FWE06 | 已发布事件不撤销 |
| FWE07 | 不强制发布剩余普通事件 |
| FWE08 | 不启动新普通消费者 |
| FWE09 | 保留已提交未发布事件事实 |
| FWE10 | 不永久保留完整 Payload |
| FWE11 | Ticket 与事件发布独立 |
| FWE12 | 后续故障不改写成功事务结果 |
| FWE13 | 必要 Completion 和 Cleanup 独立于普通事件 |
| FWE14 | 资源清理不依赖 Removed Event 消费者 |
| FWE15 | 故障报告不依赖普通 ECS Event |
| FWE16 | Owner/Coordinator 管理 Fault Report |
| FWE17 | 报告拥有型且有界 |
| FWE18 | 报告不保留非法 ECS 借用 |
| FWE19 | 诊断不无限保活资源 |
| FWE20 | Drain 后释放不需要的待发布 Payload |
| FWE21 | 不自动向重建 World 重放 |
| FWE22 | 首版无通用持久 Event Log 或 Replay |

故障报告不是业务事件；报告构造及清理不得阻塞自身执行域。具体报告类型与容量待验证。

## Run、分片与跨帧请求

### 哪些工作限制 System 后继

| 工作 | 谁负责推进 | 何时允许继续 |
|---|---|---|
| Parallel Each、Build Jobs、归并节点 | 本次 Run 持有执行数据，内部 DAG 表达先后关系 | 最慢分片及必要归并结束，才能移交局部输出和放行正常后继。空查询也须完成。 |
| 外部资产加载或其他跨帧请求 | 领域持有 Producer，World 管理自己的等待和写回 | System 交出拥有型输入并处理接纳结果后即可返回。后继只能依赖当前已可见状态。 |
| 延迟命令及事务 | 结构执行器在适用边界播放 | 同阶段显式 after 只保证执行顺序。需看见新结构的消费者放在提交之后，重新绑定 Query。 |
| Event | 配置的发布点负责合并与切换 | 读者按 EV 读取已发布批次。System End、结构提交或 Ticket 成功都不隐式发布事件。 |

若分片必须等 Game 回调，而 Game 正在等待分片，则不能按该图执行。将依赖拆到后续执行段，或把跨帧工作交给领域。System 内不得等待依赖其 End 的事务 Ticket。Web 单线程上，未完成的执行段保留当前进度与借用，交还宿主后继续推进。不得重跑已经提交的段，也不得趁让出控制时开放冲突访问。实际 Jobs 推进能力待验证。

### 同一需求如何避免逐帧重复启动

以下以只接受最新配置的加载为例。状态可放在组件、World Resource 或领域记录中，按声明取得写权限。分片不能同时无保护地改共享记录。按顺序消费的事件和累加操作不适用这个例子。

1. 在授权范围内读取当前意图。相同目标已有匹配的在途请求、待写回结果或有效绑定时，不因下一次 Update 再次启动。失败后的重试由领域明确决定。
2. 发起前先建立可识别本次尝试的记录，覆盖缓存立即命中、同步拒绝和延迟完成三种路径。只有实际接纳才能确认在途。拒绝时只撤销本次预留。若结果已经到达，不得用迟到的提交返回值把状态退回等待中。
3. 目标改变或明确重试时区分新旧请求。即使目标从 A 变 B 又变回 A，第一次 A 的完成也不能替代新请求。后台只交付拥有型结果。传递失败、队列满或关闭时必须有可达的收尾路径，不允许永久占住在途标记。
4. 安全点重新查找目标并验证资格。成功、错误、取消和清理都只影响对应请求。旧操作仍须回收自身资源，不得清掉新请求的在途状态。业务要求的重试不能靠重复执行整个 Run 实现。

### 失败与停止

提交前准备好 Run 的所有权及必要清理路径。区分明确未接纳、已启动但观察注册失败、观察者取消。后两种情况仍跟踪真实 Run，不能重新提交同一工作来补观察。失败时禁止正常后继，已启动节点继续安全收尾。若普通 End 被取消跳过，必要清理仍由 Run 的存活路径接管，避免重复移交或释放。完成通知不能依赖已经丢弃的普通事件。

首版执行基线为顺序运行。使用相同输入和相同逻辑分片，打乱物理完成顺序，对比输出序列、访问冲突、失败归属及释放时点。不同外部接纳顺序、不同浮点归并方式不在该等价承诺内。关联规则见 [结构窗口与外部批次](ecs-access.md)和[组件写回与更新保证](component-lifecycle.md)。

## Physics 与动画的执行边界

执行计划中的 before/after 解决 System 间顺序，不能代替物理步实际完成。把动画采样和运动意图所需的 CPU 计算归并后，交给 Game Coordinator 执行物理阶段。不得让 ECS Worker 持有查询借用并等待即将执行的 Step。物理回调只交付拥有型数据。依赖本步结果的后续系统待相关写回完成后再取得访问权限。见[物理步与查询边界](physics.md)。
