<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 共享访问权限与跨模块能力验收

实现候选 `ac9c002c`。在 Windows 验证 [PLAN-131](../plans/PLAN-131-meta-value-access.md) 的共享权限签名与
[PLAN-130](../plans/PLAN-130-meta-open-capabilities.md) 的跨目标调用。早期值位置迁移的
候选与验证范围见[原验收记录](2026-11-25-plan131-meta-value-access.md)。

| 构建 | 实际验证 |
| --- | --- |
| Windows Clang Debug，共享 | 候选全量构建通过；按 CPU 标签排除 GPU 与手工用例后，214 项测试全部通过，含 Meta 实例、能力、反射 JSON、编辑器与 Prefab 覆盖。 |
| Windows Clang Debug，静态 | 重新构建独立夹具库、实例测试和能力测试，两个测试均通过。 |
| Windows MSVC Release，共享 | 独立生成目录构建夹具 DLL，与可执行目标链接；实例测试和能力测试均通过。 |

- [跨目标能力用例](../../tests/engine/meta/type_ops_test.cpp)从库取得未注册 vector 的类型，在调用者一侧绑定真实对象。
  两个模块贡献的能力可独立读取；builtin 序列修改容器后，两种读取均反映新状态。只读降级保留绑定，
  对缺少写操作的实现请求写入返回 `unsupported`。
- 同一用例检查两个 registry 的不同配置、空源、跨表绑定、登记冲突与冻结后写入。
  释放显式 registry 句柄、Facade 和可写 View 后，只读 View 仍可使用配置；最后一个句柄释放后，
  registry 与配置的弱引用均过期。
- 使用共享构建的 Clang 配置额外实例化含两个相同 Contract 的静态贡献列表。
  编译按预期失败，诊断包含 `Duplicate static capability contract`。独立编译检查还验证省略 View 的 Contract 可以查询类型；旧 `template<bool>` 签名无法绑定实例。
- [拥有值测试](../../tests/engine/meta/instance_test.cpp)覆盖四种存储状态的 `access()`。
  编辑、属性路径、序列化、资产快照及资源寿命的回归进入上述共享构建 CPU 集合。

本机未检测到 `emcc` 或 `EMSDK`。仓库现有 [Web 验证入口](../guides/building.md)仅构建任务调度器，Meta 的 Emscripten 运行证据仍缺。本次未运行 Emscripten、GPU、手工用例或远端版本矩阵。
版本候选范围见 [VER-053](../plans/VER-053-0.53.0-meta-access.md)。
