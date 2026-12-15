# Gneiss 旧版

> 以下内容描述隔离前的工程。当前入口见[根目录](../README.md)。

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](../LICENSE)
[![C++](https://img.shields.io/badge/Standard-C++20-blue.svg)](https://en.cppreference.com/w/cpp/20)
[![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux-lightgrey.svg)](https://github.com/synchronized/gneiss)

**Gneiss** 是一款基于 [Granit](https://github.com/synchronized/granit) 构建的现代 C++20 游戏引擎。项目融合 ECS 的高性能数据驱动架构与服务导向的资源管理方式，致力于提供模块化、高性能且对开发者友好的游戏开发环境。

> [!WARNING]
> 项目目前处于早期活跃开发阶段，API 尚未稳定，不建议直接用于生产环境。

## 设计目标

- **模块化架构**：各系统以独立服务的形式提供，并通过轻量级资源句柄（RID）交互。
- **高性能数据驱动**：以 ECS 作为核心数据层，改善数据局部性并提高 CPU 缓存利用率。
- **分层数据管理**：采用场景树与 ECS 双栈架构，兼顾开发便利性和运行效率。

## 架构概览

Gneiss 分为逻辑层、ECS 数据层、服务层与后端层。场景树通过实体 ID 映射到 ECS，
上层持有引擎资源强引用，Render Service 通过 RID 管理渲染后端对象。

项目解决的问题及与 Granit 的职责划分见[项目目标与边界](../docs/concepts/project-scope.md)，完整的
分层关系和技术方向见[总体架构](../docs/concepts/architecture.md)。已发布版本见
[版本归档](../docs/versions/README.md)。

## 开始使用

当前工程提供内部原生 C++20 Application、World、Scene Tree、Render Service、
输入与动作映射、统一诊断、离线 glTF 资产编译器，以及 version、交互纹理神殿和 Lantern 灯廊
示例。公共 C ABI、对象 SDK 和动态 Game Module 已撤销；同源码宿主直接使用内部接口。
选择与平台匹配的 preset，例如：

```sh
cmake --preset windows-clang-debug
cmake --build --preset windows-clang-debug
ctest --preset windows-clang-debug
```

Granit 是当前必需依赖；图形示例需要可用的窗口环境和 GPU 驱动。完整构建、测试和示例运行命令见
[构建与测试指南](../docs/guides/legacy-building.md)。

安装包在 `share/gneiss/templates/game` 提供纯场景工程模板，可通过 `gneiss_runtime` 运行。
动态 Game Module 已撤销，客户游戏逻辑注册方式留待后续设计。

你可以通过 [Issues](https://github.com/synchronized/gneiss/issues) 提交建议或跟踪开发进展。

## 文档

使用指南、接口参考、架构说明和版本归档统一收录在 [Gneiss 文档中心](../docs/README.md)。
面向使用者的版本变化记录在[变更记录](../CHANGELOG.md)。

文档的职责、目录、模板和维护规则见[项目文档规范](../DOCUMENTATION_GUIDE.md)。

## 参与贡献

欢迎参与 Gneiss 的开发。在提交代码前，建议先创建 Issue 描述使用场景、目标与初步方案，以便共同确认实现范围。

## 许可证

本项目基于 [MIT License](../LICENSE) 开源。
