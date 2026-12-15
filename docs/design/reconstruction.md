<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 重建边界与数据保护

[目标设计](README.md) · [总体架构与执行域](architecture.md) · [Caors 消费边界](caors-integration.md)

先区分需要保留的作者数据、可独立核验的算法和必须重新设计的运行时。下表只说明目标处置方式，不构成删除源码、测试或数据的授权。

## 模块处置

核心运行时按契约独立重建。旧代码只用于定位边界和需要保护的数据，不作为新模块的实现蓝本。独立算法需要单独验证输入、输出、所有权和许可证。保留的作者数据先备份并核对引用，必要时一次性转换。

| 模块 | 策略 |
|---|---|
| World / Entity | 按契约独立重建 |
| ECS Scheduler | 按契约独立重建 |
| Transform / Hierarchy | 按契约独立重建 |
| IO | 按契约独立重建 |
| VFS | 按契约独立重建 |
| Asset Registry / Manager / Loader / Storage / Streaming | 按契约独立重建 |
| Scene / Prefab / Resolver / Instantiation | 按契约独立重建 |
| Editor Document / Undo / Play World | 按契约独立重建 |
| Rendering Integration | 按契约独立重建 |
| Application / Runtime | 按契约独立重建 |
| Asset Pipeline（仅独立 glTF、PNG、KTX2、tangent 算法） | 逐项核验独立算法 |
| 旧完整 Window 管理架构 | 退役。不恢复 Granit Window（GC-A10） |
| SDL3 Host / Platform Event / Input State / Mapping | 新建实现 / 按契约独立重建，按新契约 |
| 独立输入计算算法 | 选择性复用，仅任务允许清单 |
| Editor UI | 选择性复用，仅独立控件/绘制算法，不继承旧 Document/Selection/World 状态 |
| Project Model / Host / Protocol / Scripting / Animation | 按新契约实现 |
| Physics Integration | 新建实现，Jolt |
| Base / Core / Math / Meta / Serialization / Async / Jobs / Logging → Caors；EnTT storage；Jolt Physics 新实现 | 上游替代或新建实现 |

## F03 完整版本目标、实施依赖与集成检查点

正式开发顺序：Caors → Granit → Gneiss。每个项目完成当前已确认版本范围的全部必需契约与验收、固定可消费版本后，进入下一项目正式实施；不新增虚假技术依赖。项目内部按实际 DAG 推进；上游缺陷按原契约修复并重新验收、更新 Pin。明确 Future/Optional/Deferred 不自动纳入版本；不得以检查点缩减版本。

- SLC01：当前版本以已确认且纳入版本范围的完整设计为交付目标。
- SLC02：实施计划覆盖全部当前版本契约。
- SLC03：项目顺序固定，项目内按真实能力 DAG 实施。
- SLC04：纵向切片仅作集成检查点。
- SLC05：Demo 不替代正式契约。
- SLC06：禁止破坏最终架构的临时实现。
- SLC07：未实现能力保留在原活动计划。
- SLC08：缩减版本范围须用户明确确认。
- SLC09：检查点通过不代表模块或版本完成。
- SLC10：发布须满足全部必需契约及验收。
