<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# PLAN-131 Meta 原生值与属性位置验收

2026-11-25，本地候选提交 `7b256ab7`。

## 迁移结果

- `instance` 持有类型与真实对象借用。`value_ref` 持有逻辑位置及访问器。
  `property.bind()`、`object_view.member()` 与 `resolve_path()` 返回相应读写权限的位置。
- 编辑器、运行时属性、Prefab 和序列化通过值位置及现有路径操作读写。
  计算属性通过拥有值跨越 getter 调用。子项编辑由路径写回，显式提交由 `set()` 完成。
- 能力 View 绑定真实对象，退出用于直接接收属性代理的回调接口。
- 回归覆盖内外 setter 拒绝、计算属性的只读访问、引用 getter 权限、过度对齐、
  不可复制返回值、registry 保活和禁止从临时拥有值借用。

## 本地验证

| 构建 | 验证结果 |
| --- | --- |
| Windows Clang Debug 共享 | 全量构建通过，CPU 筛选的 214 项测试全部通过，含反射编辑器和 Prefab 覆盖。 |
| Windows Clang Debug 静态 | `gneiss.meta-instance` 和 `gneiss.reflection-json` 通过。 |
| Windows MSVC Release 共享 | 同两项测试通过。使用独立生成目录。 |

共享构建通过 `ctest --preset windows-clang-debug -L cpu -LE 'manual|gpu' --parallel 4 --output-on-failure` 验证。
GPU、手工、Emscripten 及远端版本矩阵留给 [0.53.0 版本验收](../plans/VER-053-0.53.0-meta-access.md)。
开发环境未检测到 Emscripten 工具链。能力的领域接入继续由 [PLAN-130](../plans/PLAN-130-meta-open-capabilities.md) 跟踪。
