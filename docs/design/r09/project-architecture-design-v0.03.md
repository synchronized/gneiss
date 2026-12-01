---
document_id: project
title: Gneiss 项目架构总览 v0.03
version: '0.03'
status: draft
kind: architecture
updated: '2026-11-27'
supersedes: '0.02'
dependencies: []
related:
- project-development-guidelines
- core-refactoring
- meta-refactoring
- serialization-refactoring
- scene-prefab
- editor
- asset
- io
- vfs
- async
- memory
- container
- architecture-review
- refactoring-roadmap
legacy_filename: project-architecture-design-v0.01.md
---

# Gneiss 项目架构总览 v0.03

R09 核心目标设计审查完成，仍为 draft，未验证源码。有效版本由最新 docs-index 决定。

Base ← Core ← Meta ← Serialization；上层可直接依赖更低层。Base 提供内存、容器、字符串、身份、错误；Core 提供 Storage、Owned Object、Arena、Value/Path/Patch；Meta 提供 Registry、Any/Any Ref/Value Ref、Property、Capability；Serialization 提供 Contract、Plan、Capture/Construct/Restore Into/Replace。无统一 Object 基类、全局 Registry 或通用 Service Locator。

领域模块依赖建议：Async→Base/Core；IO→Base/Core/按需 Async；VFS→IO；Asset→VFS/Async/Serialization；ECS→Base/Core；World→ECS/Meta/按需 Asset；Scene/Prefab→World/Serialization/Asset；Render→Base/Core/按需 Asset；Editor 组合领域模块。具体领域设计尚待核实，不将此表视为已实现 CMake 图。

领域身份与生命周期独立：GUID 引用不保活目标，运行时 Handle 由领域解析。Scene/Prefab/Editor 保留原有权威逻辑数据与 Override 方向；原生同步失败不等于逻辑提交回滚。Asset/Async 完整设计尚待补齐。

重大决策：自定义 Resource Allocator、非拥有 Resource；Any 支持不可移动原生类型；instance 改 any_ref；Registry Owner 显式共享、普通 Handle 借用；Construct/Restore Into/Replace 分离。详细契约见各模块文档，历史版本不作为实施依据。R09 审查见 architecture-review，实施见 refactoring-roadmap。
