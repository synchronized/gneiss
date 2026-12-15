<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 源码目录与模块所有权

> 隔离前的引擎、工具和接口说明对应 [legacy](../../legacy/README.md)。当前构建见[基础工程](../guides/building.md)。

本文描述当前目录与构建归属。模块目录的设计依据见 [ADR-135](../decisions/ADR-135-engine-module-layout.md)。

## 顶层目录

| 目录 | 职责 |
| --- | --- |
| engine/include/gneiss/engine | 仓内 C++ 模块契约；不是已发布的对象 SDK |
| engine/base | Base 的构建入口、仓内头 include/gneiss/base 和私有实现 src |
| engine/core | 值与编辑模块的构建入口、仓内头 include/gneiss/core 和私有实现 src |
| engine/math | Math 的构建入口、仓内头 include/gneiss/math 和私有实现 src |
| engine/meta | 反射注册、实例和路径解析的构建入口、仓内头及实现 |
| engine/serialization | 格式无关遍历和 JSON 适配的两个构建目标、仓内头及实现 |
| engine/src | 实现、私有结构和后端适配 |
| runtime | 游戏宿主与运行进程入口 |
| editor | 编辑器、项目选择界面、文档与 UI |
| project | 项目配置与工程操作 |
| tooling | 离线导入、构建与发布工具 |
| protocol | 宿主间消息协议；不属于平台传输实现 |
| tests | 按被测领域组织的单元和集成测试 |
| cmake | 构建规则、第三方解析、安装与构建检查 |
| 3rd / vendor | 第三方源码与下载缓存 |
| examples / templates | 可运行示例与项目模板 |

## Engine 分层

目录表示职责，不要求每个子目录产生一个库。基础模块提供完整实现，Engine 不补齐其主体。

| 层 | 内容 | 构建所有者 |
| --- | --- | --- |
| base | GUID、字符串身份、类型 ID、引用、RID、UTF-8、路径校验、哈希 | gneiss_base |
| math | 数学值、相机参数与变换算法 | gneiss_math |
| core | value、值编辑操作、属性地址数据 | gneiss_data |
| meta | 类型反射、注册表、能力与借用视图 | gneiss_meta |
| serialization | 格式无关遍历与 JSON 适配 | gneiss_serialization / gneiss_serialization_json |
| events | 类型化信号 | gneiss_events（头文件） |
| async | 协程、共享操作、调度器与唤醒契约 | gneiss_tasks |
| logging | 日志服务、默认绑定与订阅 | gneiss_logging；输出适配 gneiss_logging_sinks |
| platform/io | 平台异步执行器 | gneiss_io |
| platform/window | 窗口、原始输入、窗口 ID 和原生句柄 | gneiss_window |
| platform/process、dynamic_library | 子进程与动态库能力 | gneiss_child_process / gneiss_dynamic_library |
| resource | CPU 资产、描述、格式与语义验证 | gneiss_resource |
| function/files、ipc | 挂载、文件请求、IPC 传输 | gneiss_files / gneiss_ipc |
| function/asset、scene、render、input、application | 资产装配、运行世界与服务协调 | gneiss_engine |
| function/diagnostics | 主循环阶段与业务诊断 | 运行领域使用的契约 |

核心依赖方向为 Base → Math → Core → Meta → Serialization → JSON → Resource，箭头表示
被下一模块依赖。Files 使用 Base 和 Async，原生线程后端另依赖 IO。窗口依赖 Base 与私有 Granit 适配；平台不依赖运行世界。

Base 消费者链接 `gneiss::base`，通过 `<gneiss/base/...>` 包含仓内接口。
通用类型名称和身份定制点由 Base 提供。数学类型的身份特化随对应的 Math 类型头提供。
Core 在 `gneiss` 命名空间定义属性地址数据，反射解析与 variant traits 归 Meta。
资源编辑策略属于 Resource，实体 ID 与运行对象接口属于 Function/Scene。

## 所有权与部署

共享构建中 Base 的身份表、Meta 默认注册表、Logging 默认服务各由一个动态库持有。
错误、结果和断言契约归属 `gneiss/base/error.hpp`、`result.hpp`、`assert.hpp`。
断言头是 libassert 的内部适配，使用方显式声明依赖，不由 Base 自动传播。
`engine/export.hpp` 仅定义 Engine 的 `GNEISS_ENGINE_API`，Base 使用自己的 `GNEISS_BASE_API`；
使用导出宏的头显式包含所属模块的导出头，不通过错误类型间接引入。
静态配置也由各模块独立传播，Base 不传播 Engine 的编译定义。

每个模块使用自己的导出宏。复制实现进宿主会破坏这种唯一性，普通测试必须链接生产目标。
需要注入静态 libassert 处理器的死亡测试单独使用同模块夹具，并在 CMake 中说明原因。

IO、Files 与 IPC 在共享构建中使用同一 libuv 动态库；静态构建复用上游 uv_a。
依赖解析脚本只创建第三方目标，不注入 Gneiss 业务源文件，也不重复编译 libuv。

Resource 不依赖运行服务。需要 Granit 或载荷准备的 mesh/texture/png 解码实现位于
function/asset/loaders；普通资产描述和二进制格式仍属于 Resource。
Window 只采集平台事件，Input 负责动作解释；原始事件不包含 Granit 类型。
运行循环的计时观察由 Function 维护，平台窗口不记录业务主循环阶段。

World 拥有 ECS、层级与场景成员；game_object 和 scene_instance 为借用句柄。
Prefab 覆盖、文档历史属于编辑领域，不能从运行 World 自动还原创作意图。
具体运行语义见[场景参考](../reference/scene-instance.md)。

Base 的运行类型身份由 `type_id.hpp` 提供，编译器类型名提取属于
`gneiss/base/detail/compiler_type_name.hpp`，身份表由 Base 实现唯一持有。
编译器名称只用于相同工具链和 ABI 下的进程内去重，不是反射显示名称或持久化 GUID。

Meta 的 `registry.hpp` 提供注册表创建、冻结和遍历；`resolve.hpp` 提供全部类型查询重载，
查询使用方显式包含后者，注册表头不反向包含查询头。非模板查询实现与私有注册表一起保留在
`registry.cpp`，不额外暴露状态或增加转发层。

Meta 的 `type.hpp` 是类型能力汇总入口，统一包含内置 capability；能力头依赖
`detail/type_definition.hpp`，避免反向包含汇总入口产生循环。对象实例视图与其他实例视图
统一由 `instance.hpp` 引入；仅查询类型能力不需要引入实例操作。

## 属性路径与值编辑

`<gneiss/core/property_id.hpp>`、`property_path.hpp` 在 `gneiss` 命名空间定义字段身份和路径数据，
`value_edit.hpp` 提供值树差异、整组应用和容错重放；它们不依赖反射注册表。
`<gneiss/meta/resolve_path.hpp>` 提供 `meta::resolve_path()`，通过反射能力定位实际对象成员。
保存路径的资源或编辑器数据头通过 `gneiss::data` 使用 Core 值模块；实际解析反射对象的实现文件显式包含 Meta 解析头。
Prefab 与文档编辑复用这些能力，目标定位、撤销和业务冲突处理仍由各自领域承担。

## 构建与验证

基础消费者直接链接所需模块，例如 gneiss::meta、gneiss::serialization_json；不为了 JSON
处理链接 Engine。Engine 部署目标保留场景与渲染运行实现，Function 自己维护源码列表。
构建命令以[构建指南](../guides/building.md)为准，测试策略见[测试指南](../guides/testing.md)。
安装包导出链接目标和运行文件，不把仓内头文件契约描述成稳定公共 C++ SDK。

## 仓内头路径

Base、Math、Core、Meta、Serialization、Events、Logging 和 Async 从各自的 `include/` 提供 `<gneiss/模块名/...>`。
其余引擎模块暂用 `engine/include` 下的 `<gneiss/engine/...>`。链接对应目标即可取得仓内头路径。

## 资源目录

resource 持有 CPU 资产与描述，function/asset 持有加载协调和需要后端能力的载荷准备。
文件挂载与 IPC 在 Function，IO 执行器在 Platform，不把服务实现下沉到 Resource。

### CPU 文档归属

资源描述只表达可保存的数据；编辑文档和撤销历史归 editor/documents，运行实例归
function/scene。共享描述不会自动获得运行世界、渲染服务或编辑会话的所有权。
