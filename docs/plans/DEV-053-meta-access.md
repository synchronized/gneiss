<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# DEV-053 Meta 访问与能力实施计划

2026-11-25，步骤 1 至 4 已完成 Windows 本地验收，见[共享权限与跨模块验收](../records/2026-11-25-meta-capability-access.md)。目标范围见 [VER-053](VER-053-0.53.0-meta-access.md)。

| 顺序 | 工作 | 通过条件 |
| --- | --- | --- |
| 1 | [PLAN-131](PLAN-131-meta-value-access.md) 的拥有型值与底层调用 | 本地完成。覆盖嵌套路径、显式写回、失败和寿命。 |
| 2 | [PLAN-131](PLAN-131-meta-value-access.md) 的值位置和消费者迁移 | 本地完成。路径、编辑器及序列化共用属性位置协议，旧实例代理已退出。 |
| 3 | PLAN-131 共享访问权限签名 | `instance`、`value_ref`、builtin View、外部 Contract 及 `any::access()` 使用同一权限协议。 |
| 4 | [PLAN-130](PLAN-130-meta-open-capabilities.md) 的真实能力接入 | 未注册模板能力、两个模块贡献、配置隔离与资产引用快照通过实际调用验收。 |
| 5 | 版本候选验证和收尾 | 按版本计划补齐平台验证，记录候选与发布状态。 |

首批优先运行 Windows Clang Debug 的 Meta、序列化定向回归。候选阶段补齐共享与静态构建、
跨编译目标和版本要求的平台验证。具体命令见 [构建指南](../guides/building.md)。

## 两份草案的实施依赖

步骤 1、2 提供真实对象借用、候选值寿命与 setter 写回。步骤 3 决定外部 Contract
的模板签名，步骤 4 在该签名上验证独立构建目标的装配。
共享权限的迁移范围与退出条件见 [PLAN-131](PLAN-131-meta-value-access.md#两份草案的共同实施顺序)。
