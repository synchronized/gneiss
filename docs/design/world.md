<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# World、实体与组件存储

[目标设计](README.md) · [实体访问与结构事务](ecs-access.md) · [系统调度、并行与故障排空](ecs-scheduler.md) · [组件目录、安装与写回](component-lifecycle.md)

用两个 World 中相同的局部编号检查身份隔离。访问实体时同时核对所属 World、代次和当前阶段的权限。

## World 身份与存储 GWE01–32

- GWE01–03 由 World 独占 EnTT Registry，直接复用组件存储，移除通用 game_object 入口。
- GWE04–07 entity_ref 借用 World 和实体。访问时检查 World 域与代次，复用 EnTT 版本机制。
- GWE08–12 Transform 可缺省，Hierarchy 组件与场景归属独立。系统只在授权阶段取得原生访问，禁止公开可任意写入的 Registry。
- GWE13–16 组件反射使用 any_ref，编辑器持有逻辑地址。结构修改经过事务，脏标记独立于事件发布。
- GWE17–20 entity_id 是带域的 64 位强类型，EnTT 原生身份留在内部。非空只表示编码有效，存活性由 World 查询。改动前核对 EnTT 位宽、保留值与复用路径。
- GWE21 版本有限，回绕后旧身份仍须失效。优先验证槽位退休方案，耗尽时拒绝分配，或仅在合法重建时切换身份域。编码和复用策略待实测，不复制 Registry。
- GWE22–25 运行时 ID 不持久化，World 不可复制或移动。同步使用受权限限制的借用，异步经 [Endpoint](runtime-lifecycle.md) 交付并重验身份。
- GWE26–28 无统一组件基类。区分 World Resource 和外部 Service，访问不隐式创建服务。
- GWE29–32 分开表达销毁实体和销毁子树，有子节点时默认拒绝单体销毁。统一维护场景归属，按[层级契约](transform-hierarchy.md)计算完整仿射变换。

## ECS System Scheduler ES01–ES17（已确认）

- ES01 普通 C++ System，模板 Model 擦除，每 World 独立实例，initialize/update/shutdown 同步；首版同类型默认单实例。
- ES02 Access Key 包含 domain + type，覆盖 Component/Resource/Service/Event/Structure；未声明默认独占；跨 World 共享服务首版顺序协调。
- ES03 内部非模板 execution context，外部 system_context&lt;Access&gt; 静态约束，动态访问运行时检查；不保证阻止裸指针绕过。
- ES04 复用 EnTT view/group，const 权限检查，独占阶段预建 Storage/Group；并行阶段禁止结构变化、排序及隐式创建。
- ES05 业务依赖 before/after 与访问冲突分离；冲突不推断业务方向。
- ES06 显式 DAG 验环→稳定拓扑序→按序补充读写冲突边→执行计划；读读兼容，写读/写写互斥。
- ES07 Phase 为边界，Group 为组织标签，不隐式形成 Barrier。
- ES08 affinity(worker/game) 与 access_policy(declared/exclusive) 分离。
- ES09 Game Affinity 由协调者执行，首版保守分段，不在 Worker 等待 Game Executor。
- ES10 普通同步 Update 与可选 build_jobs/parallel_each；跨帧领域请求的完成不作为当前 System 的内部 Job 依赖，见[Run、分片与跨帧请求](ecs-scheduler.md)。分片节点完成后才释放 System 后继，不在 Worker 阻塞等待子 Job。
- ES11 缓存 System Execution Plan，具体 Job Graph 按分片构建或安全复用，不并发重复提交同一图。
- ES12 每 Job/Chunk 局部 Command Buffer，按 Phase/System/Chunk/Local Sequence 合并，不依赖完成顺序。
- ES13 Pending Entity 仅所属命令批次有效，Playback 映射真实 Entity，验证 generation。
- ES14 ECS Command 与 World Command 分层；Game Object/Scene/Hierarchy/组件身份及索引必须经 World 维护。
- ES15 每阶段及显式 Barrier 独占 Structural Commit；建议每完整 Fixed Tick 后提交；同阶段不假定延迟命令已生效。
- ES16 失败停止依赖后继、排空已启动任务、默认丢弃未提交命令，不回滚已写组件；失败帧不正常发布，必要清理继续。
- ES17 ECS Scheduler 不依赖 Meta；反射与编辑扩展由上层提供。

## World 分层（LA04–07、LA10–11）

Scene/Prefab 持久资产归 Resource Data，不依赖 EnTT；Scene Resource / Resolver 负责纯逻辑展开、Override/Rebase、引用重映射，供 Editor/Cooker 复用；Scene Runtime Integration 负责构造、引用解析、激活。Component 归所属领域 Data，默认不重复定义持久化 DTO，使用 CAORS Meta/Serialization/Schema。配置与运行时状态按生命周期拆分。World 不依赖 Physics；现有 world_pose_override 权威及阶段契约不变。ECS 数据交互须声明访问与阶段依赖，不以共享数据替代线程安全。

### W01–W05：存储与查询

W02 目标组合为 EnTT + Gneiss Scheduler；ECS 独立于 World、Meta、Asset、持久化。锁定 EnTT 版本，registry 优先别名或薄封装，entity 使用其原生身份；不承诺后端可替换 ABI。普通 C++ 组件无公共基类，默认 sparse set，稳定地址仅按需配置；不承诺结构变更后指针有效。复用 view/group，不自研 DSL。并行阶段预建 storage/group，禁止隐式创建池或改变组结构；具体 EnTT 并发限制以锁定版本测试为准。

### W06–W07：System 与调度

System 实例每 World 独立，模板 Model 擦除，无强制基类。initialize/update/shutdown 同步，生命周期阶段独占。访问声明 `ecs::access<ecs::read<T>, ecs::write<U>>` 同时覆盖共享资源及外部服务；未声明默认独占。Context 只开放声明允许的访问，裸 registry 仅独占阶段使用。读读兼容，写读/写写冲突，结构变更独占。显式依赖先构建 DAG 并检查环，再按稳定拓扑序为冲突节点加边（避免注册顺序与显式依赖制造环）。配置变化重建计划，每帧提交 Jobs；Game affinity 系统由协调者执行，普通 CPU 系统可并行，Web 单线程顺序执行，不阻塞浏览器。帧关键任务优先由领域调度/资源隔离保证（CAORS priority 未承诺）；不在 worker 阻塞等待子 jobs。异常停止依赖后继，排空已启动任务，失败帧不继续正常发布；不承诺回滚组件写入。

```cpp
struct animation_system {
  using access = ecs::access<ecs::read<velocity_component>,
                             ecs::write<transform_component>>;
  void initialize(system_context&);
  void update(system_context&);
  void shutdown(system_context&);
};
```

### W08：Command Buffer

每 System/工作块独立记录，拥有参数，不保存临时借用；局部创建 token 仅在所属 buffer 有效。屏障后按计划序、块序、记录序独占 playback，解析临时身份，验证 entity generation；非法命令诊断，不保证回滚。失败 System 的未播放命令丢弃；跨 World 命令拒绝。World 领域结构命令必须经 World 维护索引/层级，不直接绕过。普通 ECS 命令示意：destroy(entity)、emplace&lt;T&gt;(entity,args...)、remove&lt;T&gt;(entity)。

### W01–W03 / W14–W15：所有权与模块

World 独占 EnTT Registry；Scene/Prefab 为独立逻辑领域。world 不可复制移动，地址稳定；entity_ref 为非拥有借用，Owner 形式见 GC-A03；PImpl 待核验。entity_id 首版为带 World Domain 的 64 位强类型，不携带所有权或访问权限。普通系统通过授权 Context 访问组件并记录结构命令；Structural Context 在独占安全阶段立即修改结构。持久化对象使用组合地址，临时实体无需 GUID。关闭排空后才销毁 state。完整访问和事务定义见 [ECS Access](ecs-access.md)。

### W04–W12：运行时

组件普通 C++ 类型，Authoring 显式授权持久化，Runtime/Derived 不持久化，Tag 按需，Internal 由 World 管理。component_extension / component_ops 通过 Meta Capability 注册，Catalog 为派生索引，擦除构造/访问/移除；按 EnTT 实际存储能力验证，不统一强制默认构造或移动。Meta registry_ref 由 owner 显式保活。System Scheduler/Command Buffer 见 ecs；World 领域结构修改维护所有索引，不暴露可绕过的并行 registry。Hierarchy 首版使用私有 parent + children vector，禁止循环、跨 World、跨 Scene 父子关系；默认保留 local transform，显式 keep world 时不可分解则失败；普通 destroy 默认拒绝有子节点的实体；显式 destroy_subtree 才递归销毁。Transform TRS 与 world matrix 派生缓存分离，dirty propagation 父先子后，首版串行。Scene membership 独立于 hierarchy，最多一个 scene，可无归属；跨 Scene 移动显式且验证整棵子树关系。首版暂缓普通跨 Scene 持久引用（REF07）。

World scope 管理跨帧任务，挂起后在合法安全点重新解析 World/Entity/Component 实例身份、请求版本及访问权限，不持有未受保护的组件借用。通过领域 Endpoint 交付拥有型结果；接纳失败时不等待请求执行，调用方处理未转移的负载并结束本次交付，不等待已关闭的 World 开出下一次安全点。已接纳但未开始的请求按 WRE16 处理，见[Headless 启动与关闭验收](runtime-lifecycle.md)。过期结果按领域规则拒绝，不强制全局 latest-wins。Accepted、Terminal、Delivered、Applied、Retired 分离，不要求统一状态枚举或线性顺序（E01-D05）。关闭停止 update/新任务，排空 jobs/tasks 后销毁组件；Game 安全点继续 pump。Lazy API 不延迟访问 facade this；调用时捕获安全生命周期状态，未启动 task 不得借用已销毁 state（实现需独立 admission 控制块或明确 owner 保活契约，尚未冻结）。多 World 独立；Render World Bridge 关联 Granit Retained Render Scene，不维护独立渲染 ECS，RenderSync 有序 Delta/映射，不共享可变组件，GPU Pull 保留。

## GC-A03

world 本身为独占 Owner，不可复制或移动，地址稳定；外部可用 std::unique_ptr&lt;world&gt; 转移所有权。取消公共 world_owner，world_state 仅可作为内部实现。每 World 独占 EnTT Registry，不共享、不借用外部 Registry；不公开无约束写访问。同步借用用 world& / const world&，不默认新增 world_ref/world_view；借用不授予并发访问权限。System/Structural Context 继续负责授权，异步通过安全身份、Request Endpoint、Scope 与安全点重新验证提交，不通过 shared_ptr&lt;world&gt; 任意延长生命周期。关闭排空契约不变。
PImpl 不是强制契约；首版优先评估 Registry 私有直接成员 + 非模板状态 PImpl 的混合封装，完整 PImpl 或直接成员亦可经核验采用。不承诺隐藏 EnTT 模板依赖或稳定 ABI。
World Core 不硬编码 Scene/Rendering/Physics 等领域状态或专用操作。Scene Runtime Integration 拥有 Scene Instance、Prefab 来源及身份映射的领域契约；按 World 生命周期管理，优先复用 Registry Context Resource，具体存储、授权及销毁顺序待核验。外部设备和服务仍由领域 Owner 管理。World Core 不依赖具体资产领域。验收：独占 Registry、非移动 World、授权访问、异步关闭排空、无 Scene/GPU 反向依赖。阶段证据见[重构检查](../engineering/checklists/reconstruction.md)。

GC-A05 的姿态预检和非法写入处理见[物理接入](physics.md)。
