<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 当前引擎分层

[无窗口宿主](../../runtime/headless.cpp)通过 Application 组合项目与 World。World 管理模拟时钟、实体和调度，场景实例负责把场景数据转成实体。资产加载与文件读取在基础层完成，领域代码负责把结果应用到仍然有效的对象。

运行时使用同一套 Caors 对象和类型身份。应用退出需等待在途工作排空，关闭路径可对照[宿主用例](../../tests/engine/headers/consumer.cpp)与[World 测试](../../tests/engine/scene/world_shutdown.cpp)。完整渲染与设备协作见[目标设计](../design/README.md)。

## 源码归属

下表列出 [engine/src](../../engine/src/) 的实现和对应的原生接口领域。目标列使用构建时内部名称。

| 目录 | 现行职责 | 构建目标 |
| --- | --- | --- |
| `infrastructure/io`、`vfs`、`asset` | 读请求、挂载解析、产物与项目资产加载 | `gneiss_io`、`gneiss_vfs`、`gneiss_artifact`、`gneiss_assets` |
| `infrastructure/reflection`、`math` | 注册代、加载器和组件能力目录、姿态校验 | 原生头文件，按需编译 |
| `resource/scene`、`physics`、`media`、`audio` | 文档、解析器、描述记录与媒体块读取 | 数据及注册实现合编到 `gneiss_scene_data`，块读取调用方还需资产库 |
| `function/world`、`ecs`、`transform` | World 时钟与任务域、实体存储与调度、层级变换 | 合编到 `gneiss_world` |
| `function/scene`、`asset` | 场景实例化与领域准备、资产槽的 ECS 写回 | `gneiss_scene_runtime`，资产槽为头文件 |
| `function/audio` | PCM 播放、混音和可选设备 | 启用音频时构建 `gneiss_audio` |
| `application` | 组合注册、管理项目与 World、协调关闭 | `gneiss_application` |

[构建配置](../../cmake/testing/architecture.cmake)检查受管目标间的直接链接。
`ctest -R gneiss_isolation` 另查源码中的直接包含，包括同一构建目标内的领域边界。
这两项检查无法推断前置声明、模板实参或回调中的业务语义，评审时仍需核对所有权与实际调用。
[领域用例](../../tests/engine/)和[资产工具用例](../../tests/tools/asset/)由集成入口统一装配。
