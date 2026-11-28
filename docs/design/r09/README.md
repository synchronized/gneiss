<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# R09 核心重构设计导读

本目录保存 2026 年 11 月 27 至 28 日的七份设计原稿。下文以 Gneiss 提交 `88d282da` 为源码基线。阅读某个功能时，先看基线行为，再看对应原稿的现行契约，最后核对迁移验收项。文中的实现状态只适用于这个提交。

## 原稿与阅读顺序

仓库侧另有[引擎模块目录规划](engine-module-layout.md)，对照现有头文件、构建目标和资产草案，说明各模块的物理位置与迁移顺序。

| 要回答的问题 | 原稿 | 阅读重点 |
| --- | --- | --- |
| 每一层负责什么，领域模块在哪里组合？ | [项目架构总览 v0.03](project-architecture-design-v0.03.md) | Base、Core、Meta、Serialization 的依赖方向。Async、Asset、World 等领域之间的箭头属于设计建议，实际构建依赖仍需逐项核对。 |
| 讨论中哪些决定已经替代旧方案？ | [整体架构审查 v0.01](architecture-review-v0.01.md) | 按 R09 决策号区分用户确认、同意方向和设计默认，特别留意 Handle 寿命、不可移动对象和缺失字段语义。 |
| 谁分配和释放，哪些分配允许跨线程？ | [内存与容器 v0.03](memory-architecture-design-v0.03.md) | 方案 B 的 allocator 借用 Resource。普通堆、Arena 回收与领域预算各有所有者。 |
| 哪些值可以脱离反射系统独立存在和编辑？ | [Base / Core v0.07](core-refactoring-design-v0.07.md) | 先读 R04–R09 现行修订，重点看 Storage、Owned Object、Value、Path、Patch 的所有权和失败语义。 |
| 如何发现能力、借用对象、修改 getter/setter 属性？ | [Meta v0.07](meta-refactoring-design-v0.07.md) | 按 Native Descriptor → Registry → Property / Capability → Any / Any Ref / Value Ref → Path 阅读，结合末尾 R09 生命周期修订。 |
| 哪些反射值可以持久化，恢复失败后对象是什么状态？ | [Serialization v0.06](serialization-refactoring-design-v0.06.md) | 关注显式授权、Plan 编译、Construct / Restore Into / Replace 的差异，以及引用扫描与领域解析的边界。 |
| 哪些可以并行，怎样验收？ | [重构路线与验收 v0.01](refactoring-roadmap-v0.01.md) | P0 核实基线，P3 后 P7 可与 Meta 并行，P8 等待 P6 与 P7，P10 验证真实消费者。 |

七份原稿均标为 draft，保留原文件名、版本、决策号、代码示意、待决问题和历史附录。Core、Meta、Serialization 原稿均设有“历史基线附录”。同一问题以正文现行修订及 R09 的明确替代关系为准。例如 Meta 附录可用来追溯 Handle 保活的理由，现行寿命约定看 R09-06A。32 B SBO 是待测默认值，不能据此固定 ABI。

本组原稿引用了独立的 `container`、`project-development-guidelines` 和版本索引 `docs-index` 等资料，本次附件未包含这些原稿。本页只索引收到的版本。仓库已有的实现说明可分别从 [Core/Base](../core-base-design.md)、[Meta](../meta-core-design.md) 和[序列化](../serialization-core-design.md) 进入。

## 源码现状与目标差异

下表中“已有”限于列出的行为。“待验收”表示现有证据不足以判定整项满足 R09。表中链接指向本次对照的仓库入口，随后的实现提交应在相应 Plan 或 Record 中记录验证结果。

| 范围 | 基线已有行为与依据 | R09 目标与需要修改或验证的部分 |
| --- | --- | --- |
| 项目与领域宿主 | Application、World 已显式接收宿主表。Runtime 从场景所属 World 取得表比较项目组件，连续采样可跳过未变化节点。见 [PLAN-133 阶段 E](../../plans/PLAN-133-meta-registry-publication.md) 和[场景检视回归](../../../tests/runtime/runtime_scene_inspection_test.cpp)。 | 保留真实宿主的所有权。项目总览中的领域依赖还需对照各 CMake target，尤其区分运行期依赖和工具组合依赖。 |
| P1–P2 内存、名称与原生身份 | 已有进程内名称驻留、按文本查找及原生类型身份，见 [string_name](../../../engine/include/gneiss/engine/core/base/string_name.hpp) 和[跨编译单元类型身份测试](../../../tests/engine/core/type_id_test.cpp)。 | 名称和类型池需接入分层的分配后端。分别验证初始化无环、过对齐、跨线程释放及不同 Resource 的容器移动。已有驻留接口不足以验收整个内存层。 |
| P3 存储与对象 | [现有 any](../../../engine/include/gneiss/engine/core/meta/any.hpp) 已区分内联和堆拥有模式，另有借用模式。 | 将擦除存储提到 Core，使 Any、Locator 等复用操作表。验证不可移动原生对象直接堆构造、替换失败保留旧值、移动 Owned Object 后实际对象地址稳定。 |
| P4 Registry | 独立 builder 发布、同型跨表隔离和宿主显式传表已接入。现有 [type](../../../engine/include/gneiss/engine/core/meta/type.hpp) 和 [property / 迭代器](../../../engine/include/gneiss/engine/core/meta/property.hpp) 保存 registry_ref。 | 保留独立发布；Owner 强持，普通 Handle 借用。有效 type 要求 native descriptor。现行 PLAN-133 仍验收 GUID-only 描述与迭代器保活，需盘点消费者后修订这两项。 |
| P5–P6 借用、属性与能力 | 已有 [value_ref](../../../engine/include/gneiss/engine/core/meta/value_ref.hpp)、[sequence 能力](../../../engine/include/gneiss/engine/core/meta/cap/sequence.hpp) 和属性身份。Any 可以拥有或借用。 | Any 仅拥有，Any Ref 承接借用，Value Ref 表示可读写的位置。按值 getter 的中间节点经候选值递归写回，字段名成为稳定身份。需覆盖只写叶节点、缺失外层 setter、代理元素以及 Editor/IPC 的字段寻址。 |
| P7 Core Value 与路径 | [value](../../../engine/include/gneiss/engine/core/data/value.hpp) 已有只读共享结构化载荷，仍有数学、Optional、Variant 和引用等专用 kind。[value_edit](../../../engine/include/gneiss/engine/core/data/value_edit.hpp) 已有整批成功才发布及 diff，也有单独的容错重放。[property_path](../../../engine/include/gneiss/engine/core/data/property_path.hpp) 用数字属性 ID、下标、字符串键和 GUID。 | 收敛为 13 种逻辑值，Record 以拥有型名称为键，Tagged 按完整分支身份匹配。保留候选根批量编辑的失败保证，验证新表示下的 Diff / Patch 往返和逆 Patch，再迁移持久化路径。 |
| P8–P9 持久化 | [序列化上下文](../../../engine/include/gneiss/engine/core/serialization/context.hpp) 已能接收显式注册表，也保留默认上下文和外部引用解析器。[JSON 接口](../../../engine/include/gneiss/engine/core/serialization/json.hpp) 是现有消费者入口。 | 显式授权后编译格式无关的 Plan Set，由它保活 Registry。引用扫描只产出领域身份，目标解析归领域所有。分别验证缺少可选字段时 Construct 保留构造初值、Restore Into 保留目标已有值、Replace 使用新候选初值。 |
| P0、P10 基线与集成 | PLAN-133 在此基线记录 Windows Clang Debug 构建、218 项 CPU 和 25 项 GPU 测试通过，覆盖的是当时的实现。 | 本表是 P0 的初步对照。完整 P0 仍需 API 差异和消费者清单；跨平台、故障注入、布局与性能测量按路线图单独验收。 |

## 修订计划时优先核对的三条链路

1. **项目组件 → World → Runtime 快照。** 从采样到最后一次比较标出谁持有 Registry，哪些 type、property 或迭代器可能逃逸。把对旧 Handle 保活的依赖移到实际所有者后，再切换句柄布局。
2. **Editor 属性写入 → IPC → Runtime。** 用一个包含按值 getter 和外层 setter 的对象，追踪稳定字段名如何传输、最内层值如何安装、哪一步把候选写回根对象。分别验收成功、只读中间节点和 setter 拒绝。
3. **Prefab Override → 保存 → 重放。** 找出数字字段 ID、序列元素 GUID 和运行时 variant 下标各自的使用位置。映射到新的持久化路径后验证重排、分支不匹配和失败批次，分别保留逻辑编辑与原生同步的失败语义。

上述三条是整理原稿后建议优先核对的使用链。正式变更范围和退出条件仍由开发计划维护；讨论中的确认项、源码已经提供的行为和通过的验收可分别追溯到审查稿、实现入口和实施记录。
