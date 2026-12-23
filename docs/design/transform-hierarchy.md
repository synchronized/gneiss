<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 层级变换与姿态权威

[目标设计](README.md) · [物理步、查询与写回](physics.md) · [动画采样、混合与蒙皮](animation.md) · [场景、预制体与实例替换](scene-prefab.md)

按 v0.280 的领域约定，公开头归入 `engine/include/gneiss/function/transform/`，实现归入
`engine/src/function/transform/`。公共名称为 `gneiss::local_transform`、`gneiss::world_transform`、
`gneiss::hierarchy` 和 `gneiss::reparent_mode`。当前类型身份及使用方法见[层级与姿态](../reference/world.md#层级与姿态)。

在重挂、跨层级迁移和物理步之间核对局部与世界变换的写入者。渲染提取应使用相容的姿态版本。

- GTH01: 拆分旧 Object State
- GTH02: Local Transform 使用 Caors TRS
- GTH03: 独立领域 Component
- GTH04: World Transform 完整 Affine Matrix
- GTH05: World Transform 为派生缓存
- GTH06: Mat4 首版，紧凑 Affine 后续研究
- GTH07: Parent + Children Vector 首版
- GTH08: 不公开可任意修改的 Children Vector
- GTH09: Hierarchy 存储可替换
- GTH10: 明确兄弟顺序
- GTH11: Hierarchy 与 Scene Membership 分离
- GTH12: 普通 Reparent 禁止跨 Scene
- GTH13: 显式 Transfer Subtree
- GTH14: Transfer 使用 Prepare / Commit
- GTH15: Keep Local / Keep World
- GTH16: Keep World 不可表达明确失败
- GTH17: Reparent 失败保持原状态
- GTH18: 不静默丢弃剪切
- GTH19: Dirty 不依赖订阅者
- GTH20: Dirty Root 延迟传播
- GTH21: 可写访问保守标记
- GTH22: 精确标记受控优化
- GTH23: Revision 与 Generation 分离
- GTH24: 父先子后
- GTH25: 单线程先行再并行
- GTH26: 不强制每 Entity 一个 Job
- GTH27: 明确 Transform 阶段
- GTH28: 只读查询不隐式更新
- GTH29: 按 CMA/GTH 新契约实现矩阵与层级算法
- GTH30: 新实现不依赖 Legacy

Local TRS 为普通对象权威输入，world matrix 为派生缓存；Physics 动态姿态 override 例外沿用 PH08 B，遵循已确认 PH19–23 / GC-A05。父矩阵乘局部矩阵；keep_world 使用 inverse(new_parent)*old_world，检查可逆、有限及 TRS 可表达性，失败不改变原状态。首版 vector children 私有，保持顺序；跨场景显式事务预留容量及 dirty 记录。Dirty root 合并覆盖子树，写访问保守记录，精确标记需受控；revision 不替代 incarnation。先串行再按独立子树分片。普通查询不隐式刷新。不参考旧实现；以 GTH/CMA 为实现依据。

## Physics 约束协调

受控提交和直接写入遇到非法姿态时，按[物理步与姿态验证](physics.md)处理。
权威见 [固定步与跨域姿态](simulation.md) 与 [物理步、查询与写回](physics.md)。

## Scene 实例的层级验收

按 GTH10–17 与 [REF、ADDR 与 PO](scene-records.md)，用两个相同 Scene 的实例 A、B 验证。A 内部把嵌套对象挂到同一 Scene 的另一个合法父节点，不改变来源路径或组件身份。操作仍须满足 Prefab 根、作者权限与层级约束。相同地址在 B 有对应对象也不能作为 A 的隐式父节点。普通跨 Scene Reparent 拒绝，显式 Transfer 另按其准备与提交契约处理。

构造候选时先检查父目标存在、无环、根约束和兄弟顺序，再发布层级。让父矩阵不可逆或令 keep_world 产生不能由 TRS 表示的结果，检查父子索引、原顺序、成员归属与局部变换保持一致。不得用层级遍历代替实例归属判断。见 [嵌套实例与场景切换](scene-prefab.md)。

## 动态子节点与视觉提取验收

纯平移示例：父对象世界位置为 2 m，动态子对象由物理保持在 5 m，本地位置为 3 m。Variable 阶段父对象移至 4 m，本轮没有固定步。协调后动态子对象仍在 5 m，本地位置变为 1 m。挂在它下面的普通视觉子节点若偏移 0.5 m，世界位置应为 5.5 m。对睡眠中的 Body 重复测试，不能因父对象移动而隐式唤醒。实际旋转及缩放按 PH08 B、GC-A05 和完整矩阵处理。不可表达时走对应失败或失效路径，禁止用近似 TRS 掩盖。见[物理步与查询边界](physics.md)。
