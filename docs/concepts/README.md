<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 架构与原理

> 隔离前的引擎、工具和接口说明对应 [legacy](../../legacy/README.md)。当前构建见[基础工程](../guides/building.md)。

[文档中心](../README.md) · [目标设计](../design/README.md)

总体架构包含项目边界。具体能力请结合[现行接口](../reference/README.md)核对，源码快照仅描述各页注明的提交。

## 项目与职责

- [项目目标、核心边界与非目标](project-scope.md)
- [总体架构、模块边界与核心技术](architecture.md)
- [源码目录、模块所有权与演进规则](repository-layout.md)

## 按源码基线记录的实现

- [Core/Base 基础对象与实现设计](core-base-design.md)
- [Meta 核心对象与实现设计](meta-core-design.md)
- [序列化核心对象与实现设计](serialization-core-design.md)
- [Editor 当前行为与对象设计：文档、视口、资产和运行会话](editor-current-design.md)
- [Runtime 当前设计：World、场景生命周期与 Editor 同步](runtime-current-design.md)
