<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# ADR-133 新资产系统的所有权与替换策略

2026-11-25，已接受目标边界，实施待开始。依据为[资产架构设计 v0.5](../design/asset-architecture-v0.5.md)。

## 决策

- 引擎在 `engine/include/gneiss/engine/{asset,async,io,render}/` 和对应的 `engine/src/` 领域目录推进新架构。
  使用最终命名。已有 IO 执行器、文件后端和 Render 服务按目标语义复用或迁移。
- 持久资产引用以 GUID 表达弱身份。Handle 表达驻留需求并跟随最新成功版本；Snapshot 固定一次发布的不可变内容。
  资产管理器负责 CPU 发布，Render 负责 GPU 需求、可用版本和最后一次使用后的回收。
  同一条生产链路上每份当前内容只有一个发布者。
- 允许调整原生 API、工程结构、磁盘格式和 IPC。仓内消费者、样例、生成器、测试与说明一起切换。
  旧项目读取、双写和跨版本 IPC 兼容均不列为交付要求。如出现需要挽救的具体数据，再评估一次性转换。
- 按业务链路迁移和删除。已验证的错误传播、关闭及资源所有权行为随消费者迁移；仅验证已退役接口的测试同时退出。

## 与既有决策的关系

[ADR-107](ADR-107-resource-object-loading.md) 中的 URI 持久化和以薄资产基类约束加载的目标，由新链路逐步替换。
[ADR-087](ADR-087-render-resource-model.md) 中的运行资源强引用仍解释既有消费者；迁入的持久字段改用弱身份。
[ADR-112](ADR-112-asset-loading-protocol.md) 的固定快照、CPU/GPU 分离、失败保留已发布内容及集中依赖调度继续适用。
各旧链路的实际退出以 [PLAN-132](../plans/PLAN-132-asset-architecture-rebuild.md) 的验收为准。

## 影响

外部旧数据可能需要重新创建，混用新旧 Editor 和 Runtime 可能被拒绝。作为交换，项目可以直接围绕新所有权建立
测试和工具，并在每次切换后删除一个旧入口。程序化纹理持久化与不可见资源的驻留承诺仍待具体用例确定。
