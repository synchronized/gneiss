<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 物理步、查询与写回

[目标设计](README.md) · [固定步与跨域姿态](simulation.md) · [层级变换与姿态权威](transform-hierarchy.md)

用同一场景中的动态物体和角色检查姿态所有权、查询时点与事件交付。物理库对象留在接入层。

## PH01–03 模块、所有权、Body

Jolt 优先评估，内部适配，不建通用 Backend；公开领域 API 不暴露 JPH 类型。physics_context 按需共享 bootstrap/shape cache/jobs；每个 Logic World 独立 physics_world，由上层集成拥有。无全局 World。配置 gravity=(0,-9.81,0)、max_bodies=65536、collision_steps=1 为候选。Body motion static/kinematic/dynamic；配置 mass（支持自动 density/inertia）、damping、gravity_factor、sleep、CCD 持久化；runtime handle/contact/solver/sleep 不持久化。physics_body_handle 为 Physics World 局部身份，代次防重用；Scene 非模拟存档。

## PH04–06 Shape、Material、Filter

Collider 配置、不可变 Shape、Body 分离。封闭 variant box(half_extent)/sphere(radius)/capsule(radius,half_height)/cylinder/convex hull/triangle mesh；后两者引用 collision_mesh。collider_desc 含 local_position/rotation、geometry、physics_material ref；identified_sequence 稳定局部 GUID；component layer、is_trigger。首版一对象一普通 Body，多 Collider→Compound；仅 Collider→隐式 Static；无 Shape 不创建 Body并诊断；Trigger 为整个 Body sensor，不混合 solid/sensor。独立 sensor 对象可用于攻击区域。Shape cache 按几何、有效 scale、material 配置、asset revision，候选替换不修改共享 Shape。physics_material friction=.5/restitution=0/density=1000 kg/m³；默认内置，组合规则优先 Jolt 默认，须验证。Layer GUID→紧凑 index，冻结对称矩阵；Broad Phase 内部，Query Filter 独立。

## PH07–08 Fixed Tick 与姿态权威

World 的 simulation_clock 驱动默认 60Hz Fixed Tick，并拥有 accumulator、fixed_delta 与每个 Application Tick 的步数预算；Physics 不维护独立 accumulator 或独立模拟时钟。每个 Fixed Tick 的顺序为：Pre-physics Gameplay / Root Motion → Pre-physics Transform 更新与约束验证 → Physics Command 稳定合并 → Jolt Step → 实际 Step Completion Barrier → Physics Pose Writeback → world_pose_override / Transform Reconciliation → Post-physics Events → Structural Commit。Step 未实际完成前不得读取其最终姿态或派发对应完成事件；不使用跨帧求解协程。Static 由 World 驱动；Kinematic 由 target 驱动；Dynamic 由 Physics world pose 驱动。普通移动用 force/impulse/velocity，Teleport 明确速度、唤醒、历史重置。**方案 B：允许 Dynamic Parent，祖先有效世界变换必须是刚体变换（单位 scale、无 shear），Parent 移动不带动 Dynamic。** 自身合法正 scale 归 Shape，Box 可非均匀，Sphere/Capsule 首版均匀；禁止零/负/shear。Render previous/current pose LERP/SLERP，仅视觉，teleport/rebuild/init 重置。

## PH09–10 事件与查询

Worker callback 仅写有界缓冲，不调用 Gameplay/ECS；barrier 后合并排序，面向 ECS 的事件经显式发布点，Body Pair begin/persist/end，subshape 聚合，销毁清理，身份防重用。溢出显式诊断及恢复，若无法重建完整接触集则标记事件流失效而非假造 End；具体恢复机制待 P0。Raycast/Shape Cast/Overlap，closest/any/all（容量及截断），安全阶段同步；方向非零有限并归一化，max_distance 为世界距离。filter layers/include_triggers/ignored_body；hit body/position/normal/distance。异步批量后续。

## PH11–14 Character、Constraint、Root Motion、Cooking

Jolt Virtual Character 优先；胶囊总高度1.8m/radius .35/step .3 为候选，坡度、地面、移动平台、跳跃；输入 desired_velocity/root_motion/jump，输出实际位移/速度/grounded/normal。与普通 Rigid Body 权威互斥。Constraint 持久 scene::object_reference 两端，同 World，Body 重建重新解析；Fixed/Hinge/Distance 优先。Root Motion 仅意图，碰撞后实际位移反馈，不强补。Collision Mesh 独立 Render Mesh；同源 IR 多输出，退化删除/焊接/hull/简化/decomposition 按需。Triangle Mesh 首版 Static，Dynamic primitive/convex/compound convex；允许版本化 Jolt payload，不写原生对象布局。PH14 烘焙输入与载荷须校验顶点有限性、索引范围、几何有效性与载荷长度。

## PH15–18 执行、平台、调试、API

首版由 Jolt JobSystem 契约承载其内部动态任务与 Barrier；Jolt Step 由 Game Coordinator 在 Physics Fixed Tick 阶段同步发起并等待该 Step 的 Jolt 工作完成，不将 `PhysicsSystem::Update` 包装为会阻塞等待的普通 Caors 静态 ECS Job。Native 首版使用 Jolt 自带 JobSystem 实现作为隔离基线；Web 首版使用单线程 JobSystem，在本次同步调用内完成该步，不等待 Worker 或下次浏览器回调。必须测量一次不可切分的 Step 及连续追步耗时。后续可评估基于 Caors CPU Executor 的 Jolt JobSystem Adapter，但必须在 Jolt `QueueJob(s)` / `WaitForJobs` / Barrier 契约上实现，而不是把 Jolt 内部 Job 直接变成 Caors Graph Node；Adapter 需证明无线程池饥饿/嵌套等待死锁、正确等待 Adapter 已排队工作、仅协助执行允许的 Jolt 工作，并满足关闭排空。固定步和稳定命令顺序不等于跨平台位级确定性。Edit World 查询预览，Play 独立模拟；debug wireframe/bounds/contact/COM/constraint/sleep/stats 通过上层 Render Debug Draw。逻辑 gneiss::physics 模块（物理库边界见 Architecture），不依赖 World/Animation/Render；目录 context/world/body/shape/collision/query/character/constraint/command/asset/debug/detail/jolt。
```cpp
class physics_world {
public:
 result<physics_body_handle> create_body(const body_desc&);
 result<void> destroy_body(physics_body_handle);
 bool contains(physics_body_handle) const noexcept;
 result<void> apply_force(physics_body_handle, vec3);
 result<void> apply_impulse(physics_body_handle, vec3);
 result<void> set_linear_velocity(physics_body_handle, vec3);
 result<void> move_kinematic(physics_body_handle, const rigid_pose&, float);
 result<void> teleport(physics_body_handle, const rigid_pose&);
 result<rigid_pose> get_pose(physics_body_handle) const;
 result<void> step(float); // 候选同步边界：成功返回表示本次 Fixed Step 已实际完成，不仅表示请求已接纳。
};
```
独立 physics_command_buffer，每逻辑 system/partition 独立，稳定合并；force/impulse 不可 last-write-wins。

## PH19–23 World 集成（确认 B）

通用 runtime world_pose_override{position,rotation}，仅 Physics Integration 首版使用，单一权威，不持久化；World 不依赖 Jolt。父先子后，每次相关 transform 更新（含 Variable）以 override 生成 world matrix，保留合法视觉 scale，inverse(parent)*world 补偿 local TRS，继续更新视觉子树。Parent 移动不唤醒 Body。模拟中拒绝受控 keep_local reparent/直接姿态修改；普通 ECS 写入不保证预拒绝，Dynamic 姿态仍由 Physics 权威决定；keep_world 合法时允许；Edit Mode 可编辑初始配置。显式 teleport_subtree(root,delta,options) 上层批量操作，预验证，不保证底层失败事务回滚。受控 Editor/RPC/事务及 Transform API 对候选最终状态预验证，失败保持原状态；普通 ECS Mutable Access 保留，非法直接写入在下一相关 Transform/Physics 安全点检测，且在下一次受影响的模拟/查询前使 Binding 失效。保留 ECS 配置，不自动改 Hierarchy、Scale 或 Motion Type；停止 Body 参与模拟及碰撞，清理 Constraint/Contact，诊断 Entity 与非法祖先；修复后重新验证并重建。Sleep 不等于失效。Physics Integration 提供验证，World Core 不依赖 Physics；首版不强制 Dynamic Descendant Index。Prefab 单 Root 不变，多个 Dynamic 子节点可由 Constraint 连接；Hierarchy 管组织与销毁，Constraint 管物理连接。销毁子树时先解除约束再安全释放 Body。已有 Body 更新遵循 [Component Lifecycle](component-lifecycle.md)：异步资源准备在结构阶段之前，提交时重新验证身份和配置 revision，保留合法运行状态；只有证明领域隔离和无失败切换才允许原子更新。Jolt 能力尚未验证，不默认 Remove + Install。

- GPH01: Jolt private implementation
- GPH02: No speculative multi-backend framework
- GPH03: Physics core separate from ECS integration
- GPH04: Collider, Shape, Body separate
- GPH05: Authoring configuration separate from runtime binding
- GPH06: Collision mesh independent of render mesh
- GPH07: Retain PH08 B dynamic parent
- GPH08: World pose override reconciles GTH
- GPH09: Reject unrepresentable physics transforms on controlled paths; detect invalid direct ECS writes at safe points and invalidate binding per GC-A05.
- GPH10: Simulation clock owns fixed step
- GPH11: Explicit step completion and pose synchronization
- GPH12: Jolt own JobSystem contract is the first-version baseline; a shared Caors Executor adapter is a later, separately verified optimization.
- GPH13: Physics commands separate from ECS structural commands
- GPH14: Callbacks do not mutate World; deliver owned bounded data, validate Body/Entity binding after actual Step completion. Coordinator waits only if completion does not require its blocked callbacks or held locks.
- GPH15: Body updates follow component prepare/commit；配置与模拟状态分离，姿态、速度、睡眠、Contact、Constraint 的保留由具体操作定义；复合修改验证最终候选。Jolt 隔离及无失败切换须原型验证，不能证明则拒绝强事务或采用明确允许的延迟激活。普通 ECS 写入在相关安全点检测并使非法 Binding 失效，不回滚整个 System。
- GPH16: Revalidate identity after async shape preparation

Retain PH08 B: rigid ancestor constraint, no implicit parent motion for dynamic body, runtime override, local compensation, explicit teleport, reject invalid transforms on controlled paths; direct ECS writes follow GC-A05. Static follows ECS, kinematic explicit target, dynamic Jolt pose; interpolation visual only. World simulation_clock 提供 Fixed Tick（Physics 不维护独立 accumulator）；顺序为 Pre-physics Gameplay / Root Motion → Pre-physics Transform 更新与约束验证 → 稳定合并 Physics Commands → Jolt Step → 实际 Step Completion Barrier → Pose Writeback → world_pose_override / Transform Reconciliation → Post-physics Events → Structural Commit。 Callback data owned and bounded; overflow invalidates incremental contact state. Shape update preserves runtime state only when verified; no blocking asset load in commit. 首版采用 Jolt JobSystem 契约：PhysicsSystem Step 由 Game Coordinator 在 Fixed Tick 阶段同步发起，Step 的 Jolt 工作通过 Jolt Barrier 完成后才允许 Pose Writeback 与事件发布。不得把 PhysicsSystem::Update 包装为会阻塞等待的普通 Caors 静态 Job。Native 首版使用 Jolt 提供的 JobSystem 实现；Web 首版使用单线程 JobSystem，不依赖 Worker。后续共享 Caors Executor 的专用 Adapter 必须实现 QueueJob(s)、Barrier、WaitForJobs 及 Adapter 自身排队工作完成等待，并验证无死锁、无不允许的协助执行及正确 Drain。Jolt 版本、初始化、Shape Scale、Web 和 Job API 仍待锁定版本后核验。候选 API 和目录名未冻结。无构建或源码修改。

## GC-A05.1–14（Accepted；PH19–23 为姿态权威来源）

受控 Editor/RPC/事务及 Transform API 对候选最终状态预验证，失败保持原状态；普通 ECS Mutable Access 保留，非法直接写入在下一相关 Transform/Physics 安全点检测，且在下一次受影响的模拟/查询前使 Binding 失效。保留 ECS 配置，不自动改 Hierarchy、Scale 或 Motion Type；停止 Body 参与模拟及碰撞，清理 Constraint/Contact，诊断 Entity 与非法祖先；修复后重新验证并重建。Sleep 不等于失效。Physics Integration 提供验证，World Core 不依赖 Physics；首版不强制 Dynamic Descendant Index。
保留 PH08 B：所有祖先有效世界变换为合法刚体（单位 scale、无 shear/reflection）；自身正 scale 遵守 Shape 约束。非持久 world_pose_override 与 Local TRS 补偿；模拟中 keep_local reparent 拒绝，合法 keep_world 允许。具体 Jolt 移除、恢复与事件 API 待核验。

## Jolt 与 ECS 之间的等待关系

按 GPH10–14、PH15–18 和 [PLT05](platform-build.md) 验证。Caors Jobs 负责有声明的 ECS 计算与分片。Game Coordinator 在输入及冲突访问结束后归并物理命令，调用领域 Step。Jolt 内部动态工作由其自身 JobSystem 协调。Step 成功返回的候选契约要求本步实际完成。若实际接口只能证明排队，不能直接用于姿态写回。

- Native 测试应在 Caors 工作繁忙、Jolt 工作线程资源受限时观察尾部耗时。检查 Coordinator 没有持有回调必需的锁，也没有等待必须由自己推进的 Game 队列。Jolt 回调只记录有界、拥有型数据。
- Web 单线程不能在 Step 内等待浏览器事件或依赖不存在的 Worker。同步求解过程中不把未完成姿态交给下一阶段。限制追步次数只能限制调用次数，仍须报告最长单步和整个宿主回调耗时。若单步已超出预算，先定位活跃 Body、接触对、约束和碰撞子步成本，不能把未完成的求解标为成功。
- Step 失败时保留实际进度与诊断，不把部分变更当作新一对完整姿态，不自动重放已消费的力或冲量。先确认已启动工作不再访问相关状态，再按领域故障和 World 关闭契约收尾。正常命令队列与 ECS 结构队列各自保留顺序。

## 查询读取哪个状态

Foot IK 或 Gameplay 查询必须说明需要步前还是步后状态。步前查询使用已验证、可读取的物理状态，不能假设尚在命令缓冲里的变化已经进入物理世界。需要本步接触结果的计算放到 Step 成功及相关写回之后。若某结果又决定本步输入，需拆开意图与后处理，或明确采用上一完整步的反馈。不得建立“等本步落脚结果才能开始本步”的依赖。

查询按实际服务实例声明访问，不能因方法为 const 就与 Step、Shape 切换或 Body 移除并行。若可变 ECS 写入使祖先不合法，在下一次受影响的查询或模拟前按 GC-A05 使绑定失效。关闭 Physics 的组合裁掉需要实时查询的节点，保留纯动画采样与混合。缺少必需能力须给出诊断，不能伪造接触。

回调产生后若 Body 或绑定已重建，按 Physics World、Body 代和相关实体绑定验证。清理旧接触记录仍按旧身份处理，不把旧事件派给复用槽位的新对象。缓冲溢出后标记增量流不完整，只有取得可靠基线后才恢复正常差分。约束先于其依赖的 Body 解除。具体 API、故障后剩余工作的确认方法和并发保证仍需实测。
