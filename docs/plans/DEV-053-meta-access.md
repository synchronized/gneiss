<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# DEV-053 Meta 访问与能力实施计划

2026-11-25，步骤 1 至 9 已完成两份草案的实施与定向平台验收，见[验收记录](../records/2026-11-25-meta-v1-design-acceptance.md)。目标范围见 [VER-053](VER-053-0.53.0-meta-access.md)。

| 顺序 | 工作 | 通过条件 |
| --- | --- | --- |
| 1 | [PLAN-131](PLAN-131-meta-value-access.md) 的拥有型值与底层调用 | 本地完成。覆盖嵌套路径、显式写回、失败和寿命。 |
| 2 | [PLAN-131](PLAN-131-meta-value-access.md) 的值位置和消费者迁移 | 本地完成。路径、编辑器及序列化共用属性位置协议，旧实例代理已退出。 |
| 3 | PLAN-131 共享访问权限签名 | `instance`、`value_ref`、builtin View、外部 Contract 及 `any::access()` 使用同一权限协议。 |
| 4 | [PLAN-130](PLAN-130-meta-open-capabilities.md) 的真实能力接入 | 未注册模板能力、两个模块贡献、配置隔离与资产引用快照通过实际调用验收。 |
| 5 | 序列逻辑元素 | 普通元素与位代理都按索引重新定位；路径、JSON、快照及 Inspector 复用位置，覆盖越界和缩容。 |
| 6 | 注册后独立增补能力 | 模块在冻结前给同一个已登记类型追加不同 Contract，整批提交和冲突拒绝均可观察。 |
| 7 | 原生值与位置完整接口 | 按参构造、工厂构造、精确 cast、复制与两种编辑、属性注册策略、只写位置和跨 registry 校验有测试。 |
| 8 | SBO 与性能验收 | 记录堆与内联候选的分配次数、遍历时间和句柄尺寸；按真实对齐和无异常迁移选择存储。 |
| 9 | 能力草案差异复核 | 核对 traits/model、builtin 与显式静态适配优先级、注册 SPI、领域引用适配、上下文传播及两份草案的验收表，逐项记录实现或已确认取舍。 |
| 10 | 版本候选验证和收尾 | 按版本计划补齐平台验证，记录候选与发布状态。 |

首批优先运行 Windows Clang Debug 的 Meta、序列化定向回归。候选阶段补齐共享与静态构建、
跨编译目标和版本要求的平台验证。具体命令见 [构建指南](../guides/building.md)。

## 两份草案的实施依赖

步骤 1、2 提供真实对象借用、候选值寿命与 setter 写回。步骤 3 决定外部 Contract
的模板签名，步骤 4 在该签名上验证独立构建目标的装配。
共享权限的迁移范围与退出条件见 [PLAN-131](PLAN-131-meta-value-access.md#两份草案的共同实施顺序)。

步骤 5 至 9 的逐项对照见[两份草案实施验收](../records/2026-11-25-meta-v1-design-acceptance.md)。
