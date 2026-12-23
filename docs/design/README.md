<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Gneiss 目标设计

这些页面从 Gneiss 开发准备包 v0.278 提取，按领域组织。版本号标识设计输入，软件版本见[变更日志](../../CHANGELOG.md)。
文中“已确认”沿用准备包对目标的标记。示例签名、目录和构建组合不保证可以直接使用，也不能据此认定仓库已实施、已验收或已发布。
查现有行为请看[接口参考](../reference/README.md)和当前源码。

v0.280 整合包中的 Slang 专题沿用 v0.59，见 [Shader 与材质](shader-material.md)和[双目标验收](../engineering/checklists/shader-material.md)。
AF04–06 的程序选择、有序绘制项、参数 GUID 与显式类型域以该专题为准。
场景提取与发布按[渲染契约 RND09–15](rendering.md)区分逻辑提交、设备应用和快照发布。
归档中的参考模型只用于核对语义，实际交付还须提供引擎与目标设备证据。

Tracy 专题 v0.1.2 补充[性能采集边界](profiling.md)，独立于原任务编号。

## 从场景进入

- **不启动窗口运行两个世界**。从[宿主关闭](runtime-lifecycle.md)进入，检查[共享加载](asset-manager.md)及[单个 World 退出](world.md)。
- **重导入嵌套预制体**。从[源身份和缓存](asset-pipeline.md)进入，核对[覆盖地址](scene-records.md)、[实例替换](scene-prefab.md)和[保存恢复](editor.md)。
- **在两个视图显示动画角色**。从[固定步](simulation.md)进入，核对[姿态权威](transform-hierarchy.md)、[动画采样](animation.md)和[视图提取](rendering.md)。

## 领域索引

| 领域 | 目标契约 |
| --- | --- |
| 架构与边界 | [总体架构与执行域](architecture.md) · [重建边界与数据保护](reconstruction.md) · [目录、分层与目标依赖](repository-layout.md) · [领域命名与身份](naming.md) |
| 构建与上游 | [平台、构建与安装消费](platform-build.md) · [Caors 消费边界](caors-integration.md) |
| 宿主与注册 | [宿主、执行域与关闭](runtime-lifecycle.md) · [注册代与领域反射](reflection.md) |
| 文件访问 | [区间读取与缓冲所有权](io.md) · [虚拟路径、挂载与文件来源](vfs.md) |
| 资产与构建产物 | [资产需求、版本发布与关闭](asset-manager.md) · [导入、身份与构建缓存](asset-pipeline.md) · [逻辑产物与物理包](artifact-format.md) · [分块读取与驻留预算](asset-streaming.md) |
| World 与 ECS | [World、实体与组件存储](world.md) · [组件目录、安装与写回](component-lifecycle.md) · [实体访问与结构事务](ecs-access.md) · [系统调度、并行与故障排空](ecs-scheduler.md) |
| 层级与场景 | [层级变换与姿态权威](transform-hierarchy.md) · [场景、预制体与实例替换](scene-prefab.md) · [对象记录、引用与覆盖地址](scene-records.md) |
| 渲染 | [场景提取与多视图呈现](rendering.md) · [Shader 与材质](shader-material.md) · [Granit 消费与交接](granit-integration.md) |
| 模拟与音频 | [固定步与跨域姿态](simulation.md) · [物理步、查询与写回](physics.md) · [动画采样、混合与蒙皮](animation.md) · [音频播放、流送与设备关闭](audio.md) |
| 玩家交互 | [输入状态、分配与回放](input.md) · [文本排版与编辑](text.md) · [运行时界面与绘制包](ui.md) |
| 脚本与创作 | [脚本绑定、调度与关闭](scripting.md) · [作者文档、撤销与保存](editor.md) · [编辑器与运行宿主协议](editor-runtime-rpc.md) |

## 实施前需要核对的差异

| 目标 | 仓库现状与核对入口 |
| --- | --- |
| GRL06、MG01 | [ADR-136](../engineering/decisions/ADR-136-native-cpp.md) 采用 C++20 原生 .h 接口与 Caors 公共类型。公开、安装细节与私有实现边界见[代码规范](../guides/coding-style.md)。 |
| GRL11 消费 Caors | [基础目标](../../engine/CMakeLists.txt)支持源码和安装包，依赖边界见[检查脚本](../../cmake/testing/check_isolation.cmake)。 |
| GRL29 的 Headless 不依赖图形设备 | [根工程](../../CMakeLists.txt)提供[无窗口宿主](../guides/building.md#运行无窗口宿主)，独立验证启动、推进与关闭。 |
| 目标身份、所有权与模块职责 | 对照[有效决策](../engineering/decisions/README.md)和实际消费者。涉及核心契约变动时先确认取舍与替代关系。 |

## 阅读和维护约定

契约编号在所属领域内解释。例如引用接入 CI04 时写明 [Caors 接入](caors-integration.md)，避免与构建检查混用。
目标冲突以原领域契约为复核起点。后续调整直接更新相应页面，保留稳定编号与取舍依据。
复核方法见[验收清单](../engineering/checklists/README.md)。重建矩阵、候选签名和交付顺序都不授予实施权限。
任务依赖与证据范围见[重建验收](../engineering/checklists/reconstruction.md)。讨论历史和临时审计留在准备包中。
