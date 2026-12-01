<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 架构决策

本目录保存已经接受的长期架构决策。ADR 记录决策发生时的背景、选择和影响；当前接口行为仍以
Reference 和实现为准。

- [ADR-001：Granit 依赖接入边界（已取代）](ADR-001-granit-dependency.md)
- [ADR-002：ECS、反射与序列化边界](ADR-002-ecs-reflection-boundary.md)
- [ADR-003：Granit 依赖来源策略](ADR-003-granit-provider-strategy.md)
- [ADR-004：使用 yyjson 解析内部 JSON 文档](ADR-004-json-parser.md)
- [ADR-005：资产 URI 与虚拟文件系统边界](ADR-005-asset-uri.md)
- [ADR-006：场景 Schema v1 持久化契约](ADR-006-scene-schema-v1.md)
- [ADR-007：首版 Mesh 与 Material 运行时资产格式](ADR-007-render-asset-formats.md)
- [ADR-008：动作标识与帧状态折叠](ADR-008-action-identity-and-folding.md)
- [ADR-009：同步诊断回调](ADR-009-synchronous-diagnostics.md)
- [ADR-010：纹理资源与后端镜像边界](ADR-010-texture-resource-boundary.md)
- [ADR-011：使用 libspng 解码首版 PNG 纹理](ADR-011-png-decoder.md)
- [ADR-012：3D 坐标、Camera 与后端变换边界](ADR-012-3d-camera-coordinate-boundary.md)
- [ADR-013：glTF 离线导入与工具边界](ADR-013-gltf-import-boundary.md)
- [ADR-014：源资产、作者格式与 Runtime 二进制资产分层](ADR-014-runtime-asset-representation.md)
- [ADR-015：索引 Mesh 与渲染后端边界](ADR-015-indexed-rendering-boundary.md)
- [ADR-016：稳定类型标识与属性访问边界](ADR-016-stable-type-property-boundary.md)
- [ADR-017：编辑器 UI 与场景渲染组合边界](ADR-017-editor-ui-render-composition.md)
- [ADR-018：Editor 以版本化工程描述作为启动入口](ADR-018-editor-project-entry.md)
- [ADR-019：Editor 源资产、派生产物与导入索引边界](ADR-019-editor-asset-workflow.md)
- [ADR-020：Editor 场景创作与 Runtime 投影边界](ADR-020-scene-authoring-boundary.md)
- [ADR-021：Transform Gizmo 与显式 TRS 边界](ADR-021-transform-gizmo-boundary.md)
- [ADR-022：逐帧 Debug Draw 边界](ADR-022-debug-draw-boundary.md)
- [ADR-023：公共 API 稳定级别与 1.x 兼容边界](ADR-023-public-api-stability.md)
- [ADR-024：Editor 与 Runtime 宿主进程隔离](ADR-024-editor-runtime-process-isolation.md)
- [ADR-025：原生游戏模块与 Engine 生命周期边界](ADR-025-native-game-module-boundary.md)
- [ADR-026：结构化日志事件与进程传输边界](ADR-026-structured-logging-transport.md)
- [ADR-027：Editor 使用单窗口 Docking 工作区](ADR-027-editor-ui-workspace.md)
- [ADR-028：Editor 与 Runtime 使用版本化本机 IPC](ADR-028-editor-runtime-ipc.md)
- [ADR-029：Runtime 检查使用只读镜像模型](ADR-029-runtime-inspection-model.md)
- [ADR-030：Runtime 属性写入使用命令与显式回写](ADR-030-runtime-property-editing.md)
- [ADR-031：Prefab 使用引用实例与复合作者身份](ADR-031-prefab-instance-boundary.md)
- [ADR-032：Prefab 实例使用稀疏字段覆盖](ADR-032-prefab-property-overrides.md)
- [ADR-033：Prefab 作者写入使用可恢复的多文档事务](ADR-033-prefab-author-transaction.md)
- [ADR-034：本机 IPC 使用协议域与统一分发](ADR-034-modular-ipc-protocol.md)
- [ADR-035：分离 IPC 传输与应用协议](ADR-035-ipc-transport-protocol-boundary.md)
- [ADR-036：资产热重载使用修订通知与事务替换](ADR-036-asset-hot-reload.md)
- [ADR-037：Scene 与 Prefab 结构热重载使用身份协调事务](ADR-037-scene-prefab-structural-hot-reload.md)
- [ADR-038：渲染线程独占 GPU 对象并消费不可变任务](ADR-038-render-thread-ownership.md)
- [ADR-039：Granit 渲染资产只作为后端投影](ADR-039-granit-render-asset-projection.md)
- [ADR-040：工程脚手架与目录包导出共用工作流](ADR-040-project-scaffold-export-boundary.md)
- [ADR-041：发布配置与可运行包边界](ADR-041-release-profile-package-boundary.md)
- [ADR-042：资产构建归属 Gneiss 工具链，Granit 只承载 GPU 契约](ADR-042-asset-cooking-backend-boundary.md)
- [ADR-043：KTX2 作为运行时纹理容器](ADR-043-runtime-texture-container.md)
- [ADR-044：运行纹理封装承载 Granit Manifest 与负载](ADR-044-texture-asset-manifest-container.md)

- [ADR-045：Editor 资产任务的线程与提交边界](ADR-045-editor-background-assets.md)
- [ADR-046：任务调度与 Service 的执行边界](ADR-046-task-scheduling-service-boundary.md)
- [ADR-047：任务契约共用线程池与协作执行模式](ADR-047-cooperative-task-execution.md)
- [ADR-048：Runtime 资产分离异步准备与受控提交](ADR-048-runtime-asset-preparation.md)

- [ADR-049：模型依赖准备与整批资源发布](ADR-049-model-asset-transactions.md)
- [ADR-050：场景加载使用隔离候选与安全点激活](ADR-050-staged-scene-activation.md)

- [ADR-053：内部 C++ 实现与 C ABI、C++ SDK 分层](ADR-053-cpp-core-and-c-abi.md)
- [ADR-054：精简源码布局与宿主边界](ADR-054-source-layout-and-host-boundaries.md)
- [ADR-055：原生 C++ 公共类型与规范头路径](ADR-055-native-cpp-sdk.md)
- [ADR-056：SDK 接口组织与调用约定](ADR-056-cpp-sdk-interface-and-adaptation.md)

- [ADR-057：资产准备的显式分步执行](ADR-057-incremental-asset-preparation.md)

- [ADR-059：主循环进展通知与有限等待](ADR-059-main-loop-progress-wait.md)
- [ADR-060：可选 CPU 性能采集](ADR-060-optional-cpu-profiler.md)

- [ADR-061：资产文件 I/O 优先复用 libuv](ADR-061-libuv-asset-io.md)

- [ADR-070：删除公共 C++ 对象 SDK](ADR-070-remove-public-object-sdk.md)
- [ADR-071：以 Granit 示例资产管理模型替换 CAORS](ADR-071-example-asset-manager.md)
- [ADR-072：普通渲染资产默认逐步就绪](ADR-072-progressive-render-assets.md)
- [ADR-073：场景结构、视觉加载与作者数据的所有权](ADR-073-scene-responsibility-ownership.md)
- [ADR-074：内部统一使用原生结果对象](ADR-074-native-result.md)

- [ADR-075：普通资源加载不再强制来源复验](ADR-075-remove-source-revalidation.md)

- [ADR-084：统一回调式文件服务](ADR-084-async-file-service.md)
- [ADR-085：渲染资产分阶段读取与纯内存解码](ADR-085-render-asset-loading.md)

- [ADR-086：场景对象身份与资源 RID 分离](ADR-086-scene-object-identities.md)

- [ADR-087：类型化渲染资源与服务生命周期](ADR-087-render-resource-model.md)
- [ADR-088：Prefab 直接实例化与非原子替换](ADR-088-prefab-direct-instantiation.md)

- [ADR-089：固定 Granit 后端依赖](ADR-089-required-granit-backend.md)

- [ADR-090：场景对象运行时状态收敛](ADR-090-scene-object-storage.md)

- [ADR-091：Prefab 作为普通对象的来源元数据](ADR-091-prefab-object-metadata.md)
- [ADR-092：共享默认 Meta 注册表](ADR-092-default-meta-registry.md)
- [ADR-093：场景与 Prefab 使用类型化组件描述列表](ADR-093-component-descriptions.md)
- [ADR-094：内存对象身份使用 guid](ADR-094-guid-object-identity.md)

- [ADR-095：场景当前状态以编辑 World 为准](ADR-095-scene-data-authority.md)

- [ADR-096：Function 层注册描述与运行组件的转换](ADR-096-scene-component-adapters.md)

- [ADR-097：Prefab 组件结构覆盖与冲突边界](ADR-097-prefab-component-overrides.md)

- [ADR-098：共享对象引用统一到 Core](ADR-098-object-reference-ownership.md)

- [ADR-099：统一 CPU 加载协议与缓存生命周期](ADR-099-unified-cpu-loading.md)

- [ADR-100：加载保护边界](ADR-100-loading-limits.md)

- [ADR-101：通用组件检查](ADR-101-component-inspection.md)

- [ADR-102：导入工具复用 Engine 描述与编码](ADR-102-importer-engine-codecs.md)

- [ADR-103：显式多态与引用按值持久化](ADR-103-inline-polymorphic-references.md)

- [ADR-104：Value 的受约束对象强引用](ADR-104-value-object-reference.md)

- [ADR-106：统一资产服务与场景实例化分离](ADR-106-unified-asset-service.md)

- [ADR-113：Meta 借用访问与序列化策略边界](ADR-113-meta-serialization-boundaries.md)

- [ADR-114：预期错误、异常边界与进程 OOM](ADR-114-exception-boundaries.md)

- [ADR-115：World 运行对象入口与场景归属](ADR-115-world-scene-ownership.md)

- [ADR-116：加载请求与执行推进分离](ADR-116-loading-request-api.md)

- [ADR-118：持久渲染场景、增量同步与帧视图边界](ADR-118-persistent-render-scene.md)

- [ADR-119：对象级通知与独立结构化日志](ADR-119-events-and-logging.md)

- [ADR-120 领域命名空间](ADR-120-domain-namespaces.md)

- [ADR-121：基础模块的构建与符号归属](ADR-121-foundation-build-boundaries.md)

- [ADR-125：类型结构与整体值转换独立](ADR-125-meta-value-conversion.md)

- [ADR-126：格式无关的值类型适配](ADR-126-serialization-adapters.md)

- [ADR-127：静态类型表示能力](ADR-127-static-representation.md)

- [ADR-129：Application 调度与宿主状态组合](ADR-129-application-scheduling.md)

- [ADR-131：宿主会话与业务状态归属](ADR-131-host-business-ownership.md)
- [ADR-132：Meta 原生值与属性位置](ADR-132-meta-value-and-location.md)
- [ADR-133：新资产系统的所有权与替换策略](ADR-133-asset-system-replacement.md)
- [ADR-134：由宿主构建并发布显式 Meta 注册表](ADR-134-meta-registry-publication.md)
- [ADR-135：按所有者组织引擎模块](ADR-135-engine-module-layout.md)
