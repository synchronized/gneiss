<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 动画采样、混合与蒙皮

[目标设计](README.md) · [固定步与跨域姿态](simulation.md) · [场景提取与多视图呈现](rendering.md)

用两个视图观察同一角色，验证视图提取不会重复推进动画。骨架换版时必须拒绝不相容的旧结果。

## AN01 模块边界

Animation 为逻辑模块；Core 依赖 Math/Core/Base/Resource Data，不依赖 World/ECS/Render/Physics；Runtime 可依赖 Physics Query。提供 Skeleton/Clip、Pose、Sampling、Blending、Graph、State Machine、Root Motion、Marker；上层负责 Animator ECS、Jobs 和 Render Sync 集成。GPU Skinning 属 Render。资产类型位于 `gneiss::asset`，Loader 显式注册，Asset 不反向依赖 Animation。

## AN02 底层库

优先评估 ozz-animation 的采样、混合、SoA Pose；Gneiss 自建 Graph、状态机、事件、参数及集成。ACL 为后续压缩候选，不同时强制两套运行时。Assimp 属导入工具。允许版本化 ozz 专用 cooked payload，但稳定身份和 authoring schema 由 Gneiss 管理，不直接持久化原生内存。P0 选用 ozz-animation 0.17.0，按[采样对照](../../tests/integration/animation/README.md)验证 Native/Web、SIMD、版本兼容及性能。

## AN03 数据与所有权

不可变共享 Skeleton/Clip/Graph Asset → 独立 Animation Instance（参数、播放时间、节点状态、缓存）→ Local Pose → Model Pose → Mesh-specific Skinning Palette。资产快照固定版本；运行时状态不写回资产。Skeleton Joint GUID 与紧凑索引、Layout Signature 遵循 AF08/09。

## AN04 Pose

`local_pose` 提供 joint_count/get/set，内部允许 SoA；`model_pose` 提供只读矩阵 span；`skinning_palette` 对应特定 Mesh Skin Binding。Pose 与 Skeleton Layout Signature 绑定。父先子后，列向量约定 M[j]=M[parent]*L[j]，根使用局部矩阵。骨骼不创建 Game Object，不复用 World Hierarchy。

## AN05 Sampling

```cpp
result<void> sample(const asset::animation_clip& clip,
                    const asset::skeleton& skeleton,
                    double time, sampling_context& context,
                    local_pose& output);
```
每实例独立 sampling_context，Job Scratch 不跨任务生命周期。缺失通道使用 Rest Pose；时间有限，Loop/Clamp 由 Player 处理；Quaternion 归一化。采样不推进时间、不触发 Marker。兼容性与输出容量须验证。

## AN06 Player

```cpp
enum class playback_mode { once, loop, ping_pong };
class animation_player {
public:
  result<void> play(asset::ref<asset::animation_clip> clip);
  void pause() noexcept;
  void resume() noexcept;
  void stop() noexcept;
  void set_speed(float speed);
  result<void> seek(double time);
  void update(double delta_time);
  double time() const noexcept;
};
```
简单播放不强制 Graph。Player 管理播放时间、速度、循环、暂停和切换；不直接修改 World 或上传 GPU。资产获取由上层协调，精确绑定/错误接口待实施。

## AN07 Blending

普通权重混合、Additive（明确参考 Pose）、Masked（Joint GUID→紧凑权重数组）。处理 Quaternion 半球一致性及归一化；权重不足使用明确的 Rest/Base Pose 策略。Additive 不直接相加 TRS/Quaternion；具体公式与数值测试待 P3。

## AN08 Blend Tree

内置 Clip、Blend、Blend 1D、Blend 2D、Additive、Mask。1D 在相邻采样点之间插值，例如 Idle=0、Walk=2、Run=6 m/s。通过 Animation Parameter 接收输入，不直接读取 Gameplay Component。2D 插值及退化处理待实施。

## AN09 Graph Asset

参数定义、Pose Node、State Machine、Transition、Clip Ref、Output。Pose Dataflow 必须无环；State Machine 转移允许环；首版禁止 Graph Asset 循环引用。Authoring 节点与参数使用稳定身份。

## AN10 Graph Instance

```cpp
class animation_graph_instance {
public:
  template<class T> result<void> set_parameter(guid parameter, const T& value);
  result<void> update(double delta_time);
  const local_pose& pose() const noexcept;
};
```
每实例独立 Parameter Storage、Node State、State Machine State、Pose Buffers、Event Buffer、Root Motion Delta。Graph 定义不可变共享。

## AN11 Graph Compiler

Authoring → 校验连接/类型/依赖 → GUID 解析紧凑索引 → Evaluation Plan → State/Pose Slot 分配 → Cooked Graph。普通指令数组和类型化 Ops，不 JIT。仅求值活跃路径；同一节点每次求值复用输出；状态推进与 Pose 求值分离，避免多消费者重复推进。

## AN12 State Machine

Transition 含 id/source_state/target_state/duration/conditions/priority。支持参数比较、Trigger、Exit Time、固定时长 Cross Fade。同优先级按稳定定义顺序，每次更新最多启动一次转移；首版不支持任意中断；Source/Target 按规定推进。同步组、Inertialization 后续。Trigger 消费、Exit Time 边界及零时长行为待测试冻结。

## AN13 Root Motion

输出 `root_motion_delta { vec3 translation; quat rotation; }`，由 Character Controller/Physics 消费运动意图，不绕过碰撞直接写 World Transform。Cooker 优先生成明确 Root Motion Track；处理循环、反向、混合及参考空间，Visual Pose 移除已提取运动，避免重复位移。按 GI19–25 使用对象局部刚体增量，不含 Scale。旋转组合、循环边界与反馈 API 待集成验证。

## AN14 Events

Marker 按播放区间触发，正向 (previous,current]，反向采用对应半开区间，Loop 拆分区间。事件含 marker GUID/name/payload/clip_time。Job 局部缓冲，Game 安全点稳定合并；面向 ECS 的事件通过显式 Event Publication 发布，不直接执行用户回调。默认主导动画路径派发，避免重复脚步声；关键 Gameplay 事件由权威 Gameplay System 管理。Seek、跨多圈、端点、主导路径切换的精确规则待实施。

## AN15 ECS

`animator_component { graph ref; skeleton ref; speed=1; enabled=true; }` 为持久配置；初始参数按契约保存。`animator_runtime_component` 管理 Graph Instance、资产版本、Pose、缓存及运行参数，不进入 Scene Serialization。热重载仅迁移兼容状态，首版不兼容则重建实例。

## AN16 Jobs / 时间域

按所属时钟读取 Gameplay 参数、推进状态、完成所需 Pose 求值并归并结果。物理相关实例先提取 Root Motion 意图，经本步运动求解、姿态写回与层级协调后再供提取。Marker 先写局部缓冲，按配置的事件边界发布。物理相关 Animation Instance 在每个对应 Fixed Tick 推进一次，Root Motion 在该 Tick 的 Physics Step 前提取；纯视觉 Animation Instance 在 Variable Update 推进。同一 Animation Instance 仅属于一个权威推进时间域（Fixed、Variable、UI/Real 或 Preview Clock），不得在多个时间域重复推进。

物理相关动画保留 Previous / Current 两份已完成的 Pose。Fixed Tick 完成后推进 Pose Buffer；Render Extraction 使用与 Physics World Pose 相同的插值参数，对移除 Root Motion 后的视觉 Local Pose 做 Render-only 插值，再生成 Model Pose / Skinning Palette。插值不推进 Graph/State Machine、不触发 Marker、不改变 Root Motion、不写回 Animation Instance 或 World。首版不在 Render Frame 重新采样动画。Pose Buffer 必须拥有或固定其所需数据，不借用可能失效的 Job Scratch。

## AN17 Skinning

Model Pose + Mesh Skin Binding → Palette → 独立拥有的 Render Sync 数据 → GPU Skinning。绑定空间一致时 S[j]=M[j]*inverse_bind[j]；一般情况需考虑 Mesh Bind/Skeleton/Object Space。首版 Linear Blend Skinning、Vertex Shader；CPU Skinning 用于测试及特殊用途，Compute/Dual Quaternion 后续。多个兼容 Mesh 可共享 Pose，不借用 Logic World 数组。Granit 接口待验证。

## AN18 Animation LOD

状态推进与视觉求值频率分离；近处每帧、中远处降频、不可见按业务需求暂停视觉求值。不得自动停止权威事件、Root Motion 或物理状态。Render 可反馈重要程度，上层传递；Animation 不依赖 Render World。首版保留接口，降频策略性能测试后实施。

## AN19 其他动画类型

Skeletal 使用 Pose Graph；Morph 使用 Weight Track；Property Animation 使用 Meta Path 与预绑定访问计划（不缓存失效组件地址）；UI Timeline、Procedural Pose Node、IK Pose Modifier、Retarget Skeleton Mapping、Cinematic Timeline 按需扩展。首版优先骨骼动画。

## AN20 扩展

类型化 Node 实现 + 轻量擦除；首版显式注册内置 Node，不新增复杂 Meta Capability。未来自定义 Node 可用稳定 Type GUID、配置 Schema、Compiler Ops 接入 Meta/Serialization。仅持久化 Authoring 配置，不保存运行时 Node State。

验收重点：Skeleton Signature、缺失 Track、循环与反向边界、Quaternion、Additive、重复求值、Root Motion 空间、并行 Pose 生命周期、热重载兼容及 Web。上述待定细节不视为已冻结；未编译或验证第三方库。
