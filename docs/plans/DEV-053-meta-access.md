<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# DEV-053 Meta 访问与能力实施计划

2026-11-25，开始实施。目标范围见 [VER-053](VER-053-0.53.0-meta-access.md)。

| 顺序 | 工作 | 通过条件 |
| --- | --- | --- |
| 1 | [PLAN-131](PLAN-131-meta-value-access.md) 的拥有型值与底层调用 | `Top.a.b` 现有路径和显式获取、赋值行为一致，验证失败与寿命。 |
| 2 | [PLAN-131](PLAN-131-meta-value-access.md) 的值位置和消费者迁移 | 路径、编辑器及序列化共用属性访问协议，逐步退出旧代理。 |
| 3 | [PLAN-130](PLAN-130-meta-open-capabilities.md) 的真实能力接入 | 未注册模板能力、多模块贡献、注册配置与实例绑定有实际使用链路。评审代理访问退出条件。 |
| 4 | 版本候选验证和收尾 | 更新参考与记录，按构建指南验证候选，满足版本范围和发布门槛。 |

首批优先运行 Windows Clang Debug 的 Meta、序列化定向回归。候选阶段补齐共享与静态构建、
跨编译目标和版本要求的平台验证。具体命令见 [构建指南](../guides/building.md)。
