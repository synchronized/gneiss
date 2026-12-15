<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 固定步与跨域姿态

[目标设计](README.md) · [物理步、查询与写回](physics.md) · [动画采样、混合与蒙皮](animation.md) · [音频播放、流送与设备关闭](audio.md)

比较一次宿主更新内零步、一步和连续追步时的物理、动画与提取顺序。

## Animation / Physics 分层（LA07–11）

Animation Core（Sampling/Blending/Pose Math/Root Motion Extraction）不依赖 Physics、World、Render；Animation Runtime 可直接使用 Physics Query（Raycast/Shape Cast/Overlap/Ground Query），不得仅凭 const 推断并发安全，必须遵守物理 Step 与 Job 调度契约。Physics 不依赖 Animation。Character/Ragdoll/Physical Animation 属组合功能，可依赖两者。Root Motion 仍按既有固定阶段和权威契约，通过运动意图与实际运动结果协作；motion_request/motion_result 为候选共享数据，不改变本地刚体增量、无补偿及物理姿态权威。关闭 Physics 时裁剪依赖它的节点，纯动画仍可用。Skeleton/Clip/Graph、Collision Shape/Physics Material、Audio 资产归 Resource Data；实例、Pose、Jolt Body、Voice 属 Function。领域 Data 可独立于 Runtime 供其他 System 使用。

## 固定步、动画与音频接入

### 一次宿主更新中谁推进状态

World 的 simulation_clock 决定本次执行多少个固定步。每步使用该步自己的输入、命令与事件区间。表中描述启用相应能力的路径，纯视觉动画、Preview 和 Headless 按配置裁剪。

| 阶段 | 产生的结果 | 禁止的重复操作 |
|---|---|---|
| 每个固定步开始 | Gameplay 准备参数，物理相关动画推进一次，必要计算结束后提取局部 Root Motion，保留 Marker 区间 | 不按 View 数量、绘制帧数或重入次数推进 |
| 运动输入 | 更新步前变换、检查约束、稳定合并命令。Character 或对应运动控制方消费意图 | 不先把同一位移直接加到 Transform，再交给碰撞求解 |
| Step 与写回 | 真实完成后按权威来源写回，父先子后协调层级，处理步后事件与结构提交 | 不累加第二份物理时间，不把执行接纳当作完成 |
| Variable Update | 纯视觉实例按所属时间域推进。协调已变化的父节点，提取合法的音频控制输入 | 不重推固定步动画，不用视觉插值覆盖物理姿态 |
| Render Extraction | 从匹配版本的已完成姿态生成视觉结果，保活必要数据并交给渲染 | 不再次采样推进状态机，不派发第二次 Marker，不产生新运动意图 |

**碰撞示例**　角色本步请求向前移动 10 cm，实际只能前进 4 cm。权威位置只增加 4 cm。视觉姿态移除已提取的运动，剩余 6 cm 不自动加入下一步。需要调整步态时，可把实际速度反馈给后续混合。示例假设局部前向与测量轴一致。旋转中的局部位移必须按实际刚体空间组合，不能把局部向量当作世界位移直接累加。

**零步与追步**　零固定步时保留上一对完成姿态，允许纯视觉实例更新。连续两步时分别求解并依次滚动 Previous / Current，提取只使用最后两份相容结果。初始化、Teleport、Body 重建时重置相应历史。Skeleton 布局不兼容时禁止跨布局混合，重新建立合法姿态基线。镜头改变不触发新的物理步。无论几个 View，Root Motion 和 Marker 的计算次数只由所属时钟决定。

**事件边界**　正向播放按 (前时刻, 当前时刻]，反向按 [当前时刻, 前时刻) 检查区间内部 Marker。连续更新在公共端点只触发一次。循环先拆分区间，不能仅比较取模后的首尾时刻。Seek 是否补发、循环首尾同一事件去重、多圈超限和主导路径切换仍需明确策略，不能凭本轮例子推断已确认。关键 Gameplay 行为不依赖可能丢失的表现事件。

具体物理访问规则见[物理步与查询边界](physics.md)。Fixed、Variable、Preview 和 UI 的推进权由实例配置决定。音频的输出采样时钟不参与模拟步数计算。
