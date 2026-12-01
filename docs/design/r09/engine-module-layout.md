<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 引擎模块目录规划

状态为仓库侧建议稿。源码基线为 `88d282da`。R09 确立了 Base、Core、Meta、Serialization 的职责，但没有规定头文件的物理路径。本文建议让每个模块在 `engine/` 下拥有自己的实现、头文件和构建入口。领域划分以实际依赖与生命周期为准。[项目架构总览](project-architecture-design-v0.03.md) · [现有目录及构建归属](../../concepts/repository-layout.md)

## 目标目录与使用方式

```text
engine/
  base/  core/  meta/  serialization/
  math/  events/  logging/  async/
  io/  vfs/  window/  process/  dynamic_library/  ipc/
  asset/  world/  scene/  render/  input/  application/
runtime/  editor/  project/  protocol/  tooling/
tests/
```

以 Meta 为例，建议由 `engine/meta/CMakeLists.txt` 定义现有 `gneiss::meta`，仓内可用的头放在 `engine/meta/include/gneiss/meta/`，实现与私有记录放在 `engine/meta/src/`。调用方链接目标后通过 `<gneiss/meta/type.hpp>` 包含类型接口；使用 sequence 能力时包含 `<gneiss/meta/cap/sequence.hpp>`。私有源码根不传播给消费者。纯头模块可省略 src。这里的 include 是仓内模块接口，发布的 C11 ABI 和可安装头仍按显式清单管理。

建议目录采用现有名词 `serialization`，与命名空间、CMake 目标及两份架构草案一致。`serialization/json` 作为同模块的格式适配，继续保留可单独链接的 JSON 目标。物理搬迁本身无需重命名 C++ 符号或改动文件格式。

## 从现有目录确定所有者

| 基线入口 | 建议落点 | 划分依据 |
| --- | --- | --- |
| core/base、core/data | base、core | Base 持有 error/result、GUID、类型身份、名称池及基础分配。Core 承担值、路径、编辑和后续 Storage、Arena。现有 Data 通过数学 kind 依赖 Math，先保留真实依赖，待新值模型接通再移除。 |
| core/meta、core/serialization | meta、serialization | 核心依赖方向为 Serialization → Meta → Core → Base，箭头表示左侧使用右侧。Core 的逻辑值路径归 Core，遍历原生对象的反射路径归 Meta。 |
| core/math、events、logging、traits、diagnostics | math、events、logging 或相应的使用模块 | 按已经存在的职责平移前三项。traits 随特化所依赖的类型归属，逐项区分基础身份与数学适配；主循环计时归 application，避免产生新的杂项目录。 |
| core/tasks、async | async | 协程 task、shared_operation 与调度器放在同一模块内核对执行上下文、唤醒和关闭责任；旧 scheduler 在运行调用链迁移前继续工作。 |
| platform/io、io、function/files | io、vfs | IO 负责文件读写与平台执行后端，VFS 负责 URI、挂载与查找。files 内混合的文件请求和挂载逻辑按职责拆分。 |
| platform/window、process、dynamic_library，function/ipc | window、process、dynamic_library、ipc | 各自拥有系统调用与后端。IPC 的字节传输和顶层 protocol 的消息模式分别演进。 |
| resource、function/asset、asset | asset、相关业务模块 | CPU 资产身份、存储、加载、类型定义归 asset，GPU 实现归 render。场景资产的磁盘数据与 scene 的组合、Prefab 重放分开；领域注册在能够同时看到双方的上层入口装配。 |
| function/scene、render、input、application | world、scene、render、input、application | World 管运行对象、组件和层级；Scene 管场景组合、实例化和 Prefab。World 与渲染服务之间的绑定由能同时依赖双方的集成代码组装。游戏动作解释归 input，原始窗口事件归 window。 |

R09 把 ECS 列为领域模块，资产草案还画出了 RHI。两者可在明确独立消费者与后端边界后成为同级模块；目录草图仅列出本次已有明确迁移来源的模块。测试继续在仓库级 tests 下按被测模块或完整使用链组织。

## 两份设计的路径差异

[资产草案第 12 节](../asset-architecture-v0.5.md) 写作 `core/async` 和 `io/vfs`，R09 总览则分别给出 Async、IO、VFS 及其依赖。建议采用同级 `engine/async`、`engine/io`、`engine/vfs`，VFS 通过构建目标使用 IO。资产草案的 CPU 资产归属、挂载语义、GPU 资源寿命仍在对应领域兑现。旧 `resource` 目录移出后，内存 Resource 和 GPU Resource 继续各自使用明确的领域名称。

## 实施顺序与退出条件

1. **提交目标边界。** 方案确定后更新或替代 ADR-128，建立迁移计划。盘点 include、target、导出宏、安装头、生成文件和边界检查脚本，尤其是生成的 build_version.h。现状文档随每条已落地的迁移更新。
2. **先验证基础模块的物理布局。** 先搬 Base，保持同一身份池和现有目标；再搬 Math、Data/Core、Meta、Serialization 与 JSON。每批同时切换生产者、消费者、测试和 CMake 的包含路径。用依赖目标传播 include 路径；消费端编译和共享/静态链接通过后移除旧路径。普通搬迁和 Any、Registry 的语义变化分开提交。
3. **按调用链拆旧领域目录。** 先走 VFS 挂载 → IO 读 → Asset 解码，再走场景资产 → World 实例化 → Render 资源同步。每条链检查目标是否形成反向依赖、是否还由 gneiss_engine 偷带源文件或链接库，以及关闭时谁释放资源。保留有业务意义的装配目标。
4. **验收旧目录退出。** 检查源码与生成头、安装清单、示例、测试及边界脚本中的旧路径；验证 C11/C++20 consumer、共享与静态构建、场景加载和 Editor/Runtime 联调。P0 可以先完成这些差异的盘点；无需等全部目录迁完才开始 R09 的基础能力实施。
