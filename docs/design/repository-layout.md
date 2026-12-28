<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 目录、分层与目标依赖

[目标设计](README.md) · [总体架构与执行域](architecture.md) · [领域命名与身份](naming.md) · [平台、构建与安装消费](platform-build.md)

逻辑层次约束引用方向。判断一个模块能否独立构建，需要同时检查源码包含关系和最终链接闭包。GRL06 的实施决策见 [ADR-136](../engineering/decisions/ADR-136-native-cpp.md)，头文件约定见[代码规范](../guides/coding-style.md)。

## 宿主、项目与工具的物理布局

按 GRL19–22、FS05 和 GC-A06 组织。下表列出目标职责，目录按实际需要建立。
产品组合不要求逐个创建库、可执行程序或统一宿主基类。

| 路径 | 职责 |
| --- | --- |
| `engine/{include/gneiss,src}` | 通用领域能力和 Application 组合，独立于游戏宿主 |
| `project/{include/gneiss/project,src}` | 轻依赖的项目模型，项目宿主按需组合引擎服务 |
| `protocol/{include/gneiss/protocol,src}` | 独立的消息、传输格式和编解码，两端适配器负责领域转换 |
| `runtime/{include/gneiss/runtime,src,app}` | 游戏运行组合及游戏宿主入口，默认不依赖离线资产工具 |
| `editor/{include/gneiss/editor,src,app}` | 编辑器文档、交互和预览，通过协议连接独立 Play 进程 |
| `tools/asset`、`tools/assetc` | 可复用的资产构建库和命令行入口，可按项目注册组件 |
| `assets`、`examples` | 共享资产和独立示例，各示例自行管理其专用输入 |

Client 与 Server 可在 `runtime/app` 下分别组装所需服务。Headless 支持无图形环境，
不创建占位渲染设备。Server 产品选择不隐含网络服务实现。Editor 不加载 Gameplay DLL。
参见[运行时生命周期](runtime-lifecycle.md)和[编辑与 Play](editor.md)。

### 项目组件进入离线构建的边界

- Project Model 描述项目与目标选择，保持轻依赖。项目配置不持有设备、World 或可执行代码地址。
- Gameplay 提供原生组件注册和业务实现。[独立 Schema 导出进程](editor.md#schema-export-与属性编辑)
  按同一项目构建交付组件身份、持久描述 Schema、迁移信息和编辑器元数据。Editor 不加载 Gameplay DLL。
- 作者数据迁移按逻辑组件类型查找目标描述。历史文档中的 Schema 只解释旧值，不能自行决定目标类型。
  缺少可信映射、迁移规则或引用语义时拒绝正式发布。
- 独立扫描需要从目标契约区分普通 GUID 与身份引用。引用声明使用跨进程稳定的身份，
  不持久化当前运行时的类型编号。扫描返回非空引用及其在组件内的路径，由 Gneiss
  关联对象和组件地址，并决定资产依赖策略。字段名和 GUID 值均不能代替引用声明。
- Cooker 组合项目数据契约与目标需要的导入器。是否编译 Shader 与是否注册某个项目的组件分别决定。
  复用同一套场景解析和引用规则。运行宿主按相容的注册代恢复组件并负责生命周期。

这些约束不预设 CLI 数量、项目文件格式或 DLL 加载协议。当前可用入口见[离线构建资产](../reference/cooking.md)。

## 正式契约

- GRL01: 当前未完成迁移目录不作为目标约束
- GRL02: 顶层按产品及职责组织
- GRL03: Engine 内部按层优先、层内按领域组织（MLA）
- GRL04: 公开头文件与实现目录按 Layer/Domain 镜像；不强制每个类型单独头文件，按语义内聚组织。
- GRL05: 公开 Include 保留 Layer/Domain，移除 engine 层级；Namespace 独立。
- GRL06: 新实现自有 C++ 头文件采用 .h，源文件 .cpp。
- GRL07: 区分 Public API、Installed Detail、Private Header。纯私有头不安装、不导出；公共模板/inline 必需的 detail 可安装，但不是受支持的直接入口。公共头及其传递依赖不得泄漏私有 Backend。按需使用 PImpl，不强制。公共头独立编译，直接包含所需定义；按需提供 fwd.h，前置声明不消除架构依赖。
- GRL07 补充（C02-D05–09 Accepted）：按需提供领域或明确 Assembly 聚合头，首版不强制项目级聚合头；不得扩大合法依赖，库内部优先直接 Include。模板可直接实现、拆分 Installed Detail（新实现默认 detail/*_impl.h）或分离非模板实现，不强制拆分或新增复杂类型擦除框架。生成头默认位于 Binary Directory；公共接口所需生成头按相同逻辑路径安装，私有 Backend 配置不公开。Build Configuration 与 Runtime Capability 分离。各物理库管理 Export Macro，粒度与名称留 C03/N9，导出不等于 ABI 稳定。Build/Install Tree 公共 Include 与消费者接口一致，不导出源码根或私有路径，正确声明传递编译及链接依赖；独立安装消费者验证可重定位、必要生成头、依赖、已承诺 Static/Shared 和 Headless 边界，不新增复杂 Packaging Framework。
- GRL08: 不保留重复通用 Base/Core
- GRL09: Function 是明确依赖层，不作为无边界杂项模块
- GRL10: 不建立通用 Resource Manager
- GRL11: 直接复用 Caors
- GRL12: World/ECS/Transform 逻辑分离
- GRL13: IO/VFS/Asset 逻辑分离
- GRL14: Prefab 归入 Scene
- GRL15: Reflection 仅领域扩展
- GRL16: Serialization 仅领域 Codec
- GRL17: Physics 内部封装 Jolt
- GRL18: Rendering 负责 Granit 桥接
- GRL19: Runtime 与 Engine 分离
- GRL20: Editor 不污染 Engine
- GRL21: Project Model 保持轻依赖；Project Host 按需依赖 Engine，Engine 不反向依赖 Host
- GRL22: Protocol 独立 DTO/Wire/Codec，不依赖 Editor/Runtime 或领域对象；两端 Adapter 转换
- GRL23: Asset Tools 与运行时 Asset 分离
- GRL24: 工具库与 CLI 分离
- GRL25: 第三方源码统一归入 3rd/，保留现有 submodule 路径。区分领域使用语义、构建解析责任和消费者；各项目维护自身依赖要求，最终宿主统一解析兼容共享依赖。Gneiss Host 直接使用 SDL3，Granit 仅可选 Surface Adapter（GC-A10）；不新增万能 Dependency Manager，不强制独立 Lock File。
- GRL26: CMake 统一依赖
- GRL27: 逻辑目录不强制对应物理库
- GRL28: Core/Engine 可采用装配 Target
- GRL29: 无 GPU Headless
- GRL30: 测试按领域及验收层次组织
- GRL31: Benchmark 独立
- GRL32: Git 文档固定文件名
- GRL33: 讨论归档版本后缀
- GRL34: Namespace 按领域
- GRL35: 不机械映射目录
- GRL36: 不提前创建空模块
- GRL37: 正式目录契约
- GRL38: AGENTS.md 引用契约
- GRL39: 目录迁移与行为重构分离
- GRL40: 退役前核验消费者
- GRL41: 新增顶层模块需依据
- GRL42: Codex 不扩大范围

## MLA01–11

- MLA01：纵向分层约束依赖，横向按领域组织；目录采用 Layer First / Domain Second。
- MLA02：Namespace 按领域，目录/Target/Layer 不要求一一对应；不因分层机械改公共 namespace。
- MLA03：上层可依赖下层，下层禁止反向依赖上层；不强制逐层链接。
- MLA04：同层依赖允许但必须保持 DAG；共享数据优先最小契约，不建立万能 common。
- MLA05：纯资产数据及 Description 优先 Resource Layer，领域保留定义权。
- MLA06：Runtime Payload/Loader 按实际依赖分层；不按 _asset 后缀机械归类。
- MLA07：Build Tools 独立分支，不默认依赖 Function；允许所需构建侧后端接口。
- MLA08：World Core 不依赖具体资产领域或高层 System。
- MLA09：允许多个 Composition Root，组织跨领域组合和注册；Application 提供默认组合但不垄断，Cooker/Editor 不强制构造完整 Application。
- MLA10：不强制逻辑模块对应独立 Target；具体依赖图待核验。
- MLA11：实施时增加 Target 依赖及分层检查。
候选层级：Application/Composition → Function → Resource → Engine Infrastructure；Caors 为基础依赖，Granit 为独立图形设施，仅需要的模块依赖。Build Tools 旁路依赖 Resource/Infrastructure。目录示意（非冻结完整路径表）：
```text
engine/{include/gneiss,src}/
  infrastructure/{asset,io,vfs,platform}/
  resource/{scene,rendering,physics,animation,audio,scripting}/
  function/{world,ecs,transform,scene,rendering,physics,animation,audio,input,scripting,ui}/
  application/
tools/asset/
```
公开与私有目录镜像原则、.h、顶层产品划分继续有效；旧平铺路径示例由本节覆盖，具体 include 路径与 Target 清单在 N9 核验，不创建空模块。

### 从开发者调用核对公开入口

按 [GC-A04 命名清单](naming.md)核对类型身份，再按下表确定声明归属。表中路径相对
`engine/include/gneiss/`。所属领域不要求每个类型独立成文件，也不表示所有目标接口均已交付。

| 调用方意图 | 公开领域 | 责任边界 |
| --- | --- | --- |
| 启动项目、创建及关闭世界 | `application/` | 宿主组合服务、推进项目与排空，独立世界仍可由显式宿主管理 |
| 推进模拟、等待下一帧、停止世界 | `function/world/` | `gneiss::world` 持有本世界的时钟、任务域与 ECS，不能创建第二套实体身份 |
| 配置系统、借用组件、提交结构变更 | `function/ecs/` | 由同一调度器检查访问与结构边界，业务代码不取得 EnTT 注册表 |
| 重挂、迁移子树、读取已提交姿态 | `function/transform/` | [层级与变换](transform-hierarchy.md)定义关系和姿态语义，结构写入沿用 ECS 事务边界 |
| 加载场景、实例化与卸载 | `resource/scene/`、`function/scene/` | 作者记录与解析独立于运行时实体，保持对象、实例与组件地址的区别 |
| 选择材质、提交视图 | `resource/rendering/`、`function/rendering/` | 资源数据不持有设备对象，服务负责代理同步和设备资源，逻辑提取由上层组合 |

审查时同时核对 [ADR-136](../engineering/decisions/ADR-136-native-cpp.md) 与
[独立消费者](../../tests/engine/headers/consumer.cpp)。候选调用示例不冻结方法签名。
对已确认的名称若发现现有对象职责不同，先核对所有者、身份和失败语义，不能靠增加同义入口掩盖差异。

## GC-A06 物理模块契约（Accepted，实施未验证）

1. Layer、Domain、Target 不一一对应；按层与领域结合，逻辑细粒度、物理适度粗粒度。
2. 按真实消费者、第三方依赖、平台、测试、部署及裁剪需求拆分；不创建空模块。
3. Scene Resource 与纯逻辑 Resolver 不依赖 World/EnTT/Scene Runtime；Editor 与 Cooker 共享 Resolver；Scene Compiler 属于 Build Tools。Scene Runtime Integration 依赖 Scene Resource 与 World。
4. Asset Core 保持独立可消费边界，不依赖具体资产领域。Scene Resource/Resolver 独立可消费；Resource 纯数据不得依赖 Function、World 或 GPU Device；允许轻量图形描述依赖，不引入不必要 GPU Runtime。后端 Payload/Loader 按真实依赖归层。
5. 提供 `gneiss::engine` 默认链接组合；优先 INTERFACE；实际 Bootstrap 由编译 Target 提供。链接不等于注册，Composition Root 显式注册。
6. 支持 Headless、Cooker、Client、Editor 等组合；首版不强制通用动态 Module Framework。
7. PUBLIC/PRIVATE/INTERFACE 按公开 API 和 usage requirements 确定；静态库 PRIVATE 仍可能传播最终链接要求；不为隐藏依赖强制 PImpl 或 Type Erasure；私有 Backend 不泄漏公共 API。
8. 检查直接及传递 Target DAG、源码 include 分层（包括同一 Target 内逻辑边界）及公共类型语义依赖；Forward Declaration 不消除依赖。最小消费者编译、链接、适用运行测试及安装消费验收；不提前建立复杂 Analyzer。构建、执行、资产、渲染与关闭依赖图独立。N9 核验实际 Target 清单及第三方依赖。
9. AUTO 优先遵守宿主明确配置（包括 BUILD_SHARED_LIBS），无宿主选择时目标默认 Native Desktop/Android Shared、Web Static；iOS 按部署核验，未知平台要求明确配置。合法显式 Static/Shared 保留，不支持的组合明确失败。Native Gameplay 共享必要 Runtime，不冻结共享库数量。Object Library 主要用于内部组织；Export Macro 按实际物理库确定。

候选：scene_resource（含 Resolver）、scene_runtime、rendering_resource、physics_resource；资源模块可按需合并；World/ECS 优先合并为 World Core，Transform 是否合并及 IO/VFS 实际划分待构建验证；World Core 不反向依赖高层领域。Physics/Rendering 独立可裁剪，跨领域协作采用明确单向依赖或 Integration。Platform 不提前独立建 Target；Resource Assembly 按需提供。Target 不决定动态库部署形式。C03-D01–10 已确认。名称和数量不冻结，`gneiss::engine` 除外。

## 产品组合与公开头边界

顶层产品目录保持；不新增重复 Base/Common/Core 源码模块。目录分层为逻辑归属，不要求创建空目录或冻结具体文件名。Platform 仅宿主基础适配，游戏 Input 归 Function；Gneiss 使用 SDL3 宿主，不重建 Granit Window Backend 或复制 Caors Async。Reflection 扩展按实际依赖归领域，运行时注册可归 Function；Codec 跟随数据模型（Scene、Rendering、Asset Manifest、Protocol 等），不默认建立独立万能模块。World Core 不依赖具体高层领域。保留历史源码路径证据。C01 已完成。

### C01-D08–12 产品职责

Application 负责组合与跨领域协调；Project Model/Host 分离；Runtime、Editor 独立；Editor Document 不进入 Resource；Protocol 独立；Tools 库与 CLI 分离。完整目录权威由项目物理架构维护，领域文档说明自身归属，不复制整树。Granit 图形领域优先，Caors 增量演进。具体文件名、Include 与 Target 留 C02/C03。

### C02-D01–04 公开头

上述 GRL04–07 为权威；例如 `<gneiss/function/world/world.h>` 仅为路径规则示意，具体文件名待核验。验收包含独立头编译、消费者构建、私有路径及 Backend 泄漏检查。

GC-A06（C03-D05–07 Accepted）：区分 Domain、Assembly、Product；Application 首版不强制拆 Application Core，Headless/Cooker 可独立组合。Project Model 不依赖 Host；Editor 不加载 Gameplay Module；Runtime 不默认依赖 Asset Build Tools，Cooker 不依赖完整 Runtime；Editor 物理拆分按需求。Gneiss 宿主直接管理 SDL3 Window/Event，GPU Core 不依赖 SDL3，Surface Adapter 可选；不建立 Granit Window Target。
