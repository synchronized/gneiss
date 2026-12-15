<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Gneiss 文档中心

这里是 Gneiss 使用指南、接口参考、架构说明和版本归档的统一入口。根 README 只负责项目介绍与最小入口；具体事实以本页链接的对应文档为准。

## 推荐阅读顺序

### 了解项目

1. 阅读项目根目录的 [README](../README.md)，了解定位与当前状态。
2. 阅读[项目目标与边界](concepts/project-scope.md)，了解 Gneiss 解决的问题和与 Granit 的分工。
3. 阅读[总体架构](concepts/architecture.md)，了解场景树、ECS、服务与后端的关系。

### 参与开发

1. 阅读[项目文档规范](../DOCUMENTATION_GUIDE.md)。
2. 阅读 [C/C++ 代码风格与语言标准](guides/coding-style.md)。
3. 通过 [GitHub Issues](https://github.com/synchronized/gneiss/issues) 确认任务范围。

## 操作指南

- [从 0.50 迁移到 0.51](guides/migrating-0.50-to-0.51.md)
- [从 0.46 迁移到 0.47](guides/migrating-0.46-to-0.47.md)
- [构建、测试与运行示例](guides/building.md)
- [测试设计与维护](guides/testing.md)
- [Tracy CPU 与任务时间线采集](guides/profiling.md)
- [从 0.47 迁移到 0.48](guides/migrating-0.47-to-0.48.md)
- [Application 与 World 的最小 C++ 示例](guides/application-world-example.md)
- [从 0.9.0 迁移到 0.10.0](guides/migrating-0.9-to-0.10.md)
- [从 0.10.0 迁移到 0.11.0](guides/migrating-0.10-to-0.11.md)
- [C/C++ 代码风格与语言标准](guides/coding-style.md)
- [在 Editor 中导入资产](guides/editor-assets.md)
- [编辑材质参数](guides/material-editor.md)
- [Editor 选择、变换与窗口交互](guides/editor-interaction.md)
- [宿主任务调度与异步纹理加载](guides/task-scheduling.md)
- [编辑组件描述](guides/component-editor.md)

## API 参考

- [异步文件服务](reference/file-service.md)
- [API 稳定级别与兼容策略](reference/compatibility.md)
- [C++ 调用边界与共享值类型](reference/cpp-sdk.md)
- [Core 版本与结果接口](reference/core.md)
- [引擎通用值](reference/value.md)
- [内部数学类型与边界转换](reference/math.md)
- [RID 有效性与 Service 生命周期](reference/rid.md)
- [World、Entity 与内部 ECS 边界](reference/world.md)
- [Scene Tree、Entity 映射与 Transform](reference/scene-tree.md)
- [Application 生命周期、时间与主循环](reference/application.md)
- [输入事件与状态快照](reference/input.md)
- [输入动作映射格式 v1](reference/input-map-format.md)
- [诊断回调](reference/diagnostics.md)
- [日志消息契约](reference/logging.md)
- [同步对象通知](reference/events.md)
- [Type Registry 与反射元数据](reference/reflection.md)
- [序列化接口与格式后端](reference/serialization.md)
- [Render 资源、ECS 组件与帧提取](reference/render.md)
- [资产 URI、目录挂载与缓存](reference/assets.md)
- [场景文件格式 v4](reference/scene-format.md)
- [场景加载、实例与卸载](reference/scene-instance.md)
- [工程文件格式](reference/project-format.md)
- [发布包清单格式 v1](reference/package-format.md)
- [游戏逻辑接入状态](reference/game-module.md)
- [Mesh Binary、JSON Mesh 与 Material 资产格式](reference/render-asset-formats.md)
- [Editor 资产索引格式 v1](reference/asset-index-format.md)
- [平台 IPC](reference/platform-ipc.md)
- [反射容器视图](reference/reflection-containers.md)

## 架构与原理

- [Editor 当前行为与对象设计：文档、视口、资产和运行会话](concepts/editor-current-design.md)
- [Runtime 当前设计：World、场景生命周期与 Editor 同步](concepts/runtime-current-design.md)
- [Core/Base 基础对象与实现设计](concepts/core-base-design.md)
- [Meta 核心对象与实现设计](concepts/meta-core-design.md)
- [序列化核心对象与实现设计](concepts/serialization-core-design.md)
- [项目目标、核心边界与非目标](concepts/project-scope.md)
- [总体架构、模块边界与核心技术](concepts/architecture.md)
- [源码目录、模块所有权与演进规则](concepts/repository-layout.md)

## 版本与决策

- [版本交付、验收结果与已知限制](versions/README.md)
- [架构决策索引](decisions/README.md)
- [变更日志](../CHANGELOG.md)
