<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Gneiss 文档中心

初次使用请先看[项目介绍](../README.md)，再按[构建指南](guides/building.md)配置环境、构建并运行测试。
重建中的实现见[基础源码](../engine/src/function/)。旧版模块可从[源码布局](concepts/repository-layout.md)开始。评审重构请先看[目标设计与现状差异](design/README.md#实施前需要核对的差异)。

| 目录 | 主要问题 | 入口 |
| --- | --- | --- |
| guides | 如何构建、接入、调试和参与开发 | [操作与开发指南](guides/README.md) |
| reference | 旧版接口、数据格式和行为有哪些约束 | [模块与政策参考](reference/README.md) |
| concepts | 模块如何协作，源码中的对象各自负责什么 | [架构与原理](concepts/README.md) |
| checklists | 怎样复查设计、交接和发布条件 | [验收清单](checklists/README.md) |
| design | 未来模块需要满足哪些契约 | [目标设计](design/README.md) · [重建边界](design/reconstruction.md) |
| decisions | 当时为何选择这种方案，哪些决策已被取代 | [架构决策](decisions/README.md) |
| versions | 各版本交付了什么，有哪些证据与限制 | [版本与验收](versions/README.md) · [变更日志](../CHANGELOG.md) |
| templates | 创建指南、设计、决策和版本文档需要哪些字段 | [文档模板](templates/README.md) |

## 参与维护

先读[项目文档规范](../DOCUMENTATION_GUIDE.md)和[代码规范](guides/coding-style.md)。
设计确认、接口可用和版本验收分别核对。实施范围与过程由任务说明、提交和 PR 追溯。
