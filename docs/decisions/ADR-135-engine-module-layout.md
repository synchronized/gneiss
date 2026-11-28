<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->
# ADR-135：按所有者组织引擎模块

2026-11-29 接受。[PLAN-134](../plans/PLAN-134-engine-module-layout.md) 负责迁移。

同一组件目前可能跨 engine/include、engine/src 及旧职责层分布。Base、Core、Meta、Serialization 已有独立职责，资产与 IO 的新调用链也跨越多套目录。

模块逐步迁入 engine/<模块名>/，各自拥有 CMake 入口、仓内 include/gneiss/<模块名>/ 及私有 src/。使用者通过链接目标获得仓内接口；是否安装仍由部署规则决定。一个模块可以保留多个有独立使用场景的目标，例如 Serialization 与 JSON。唯一身份池、私有后端及现有导出边界随所属目标迁移。

本决策替代 [ADR-128](ADR-128-foundation-modules.md) 的物理分层约定，沿用其模块实现完整、共享状态单一所有者和显式依赖约束。局部迁移期间新旧位置并存，按消费者链路退出旧路径。代价是需要同步迁移仓内 include、构建入口及检查脚本。
