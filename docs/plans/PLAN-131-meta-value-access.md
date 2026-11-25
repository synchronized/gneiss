<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# PLAN-131 Meta 原生值与属性位置

## 状态与范围

2026-11-25，0.53.0 已选的值访问链路通过本地验收，见[候选提交与平台记录](../records/2026-11-25-plan131-meta-value-access.md)。
原草案还包含共享访问权限、序列代理元素和拥有值优化。下文列出与 PLAN-130 的依赖和各项退出条件。
范围见 [0.53.0 版本计划](VER-053-0.53.0-meta-access.md)，顺序见
[DEV-053](DEV-053-meta-access.md)。分工见 [ADR-132](../decisions/ADR-132-meta-value-and-location.md)，
原始讨论见[值访问草案](../design/meta-value-access-v1.md)。
本文以现有 [属性访问参考](../reference/reflection.md)为基线。

## 目标与设计边界

- `instance` 只借用可寻址的原生对象。
- `meta::any` 表达原生对象值，支持拥有或显式借用。它复用原生 `type_ops` 管理拥有值，
  并提供只读或可写实例借用。默认可移动，复制实际值通过显式 `clone()`。
- `value_ref` 表达宿主上的一个逻辑位置，负责读取、整值写回与可选直接借用。
  从 getter 取得的拥有值由调用方持有，setter 通过显式调用提交。能力 View 绑定实际对象。
- `read_path/write_path` 为上层路径操作，组合相同的 getter、setter 和权限协议。
  若真实调用点反复持有根对象和路径，再增加转发到同一实现的便利句柄。
- `gneiss::value` 继续表示面向编辑、持久化和交换的数据。SBO、代理序列和位置操作均列入本轮验收，通用事务单独评估。共享权限签名纳入本版。

## 以两层按值 getter 验收写回

设 `Top::get_a() const -> A` 和 `A::get_b() const -> int` 均按值返回，两个属性分别登记 setter。
宿主完成登记、冻结 registry 后，将 `meta::view(registry, top)` 传给下例。
调用点只知道反射字段名。按值读取后，必须保留拥有 `A` 的局部变量直到外层提交结束。

```cpp
gneiss::error set_b(gneiss::meta::instance root, int value) {
  namespace m = gneiss::meta;
  auto top = root.capability<m::cap::object>();
  if (!top) return top.error();
  auto a = top->member("a");
  if (!a) return a.error();
  auto candidate = a->get();
  if (!candidate) return candidate.error();
  auto object = candidate->try_borrow().capability<m::cap::object>();
  if (!object) return object.error();
  auto b = object->member("b");
  if (!b) return b.error();
  auto status = b->set(value);
  if (status.failed()) return status;
  return a->set(candidate->try_borrow_const());
}
```

对相同的登记，业务侧可用下面的路径调用。字段 ID 取自注册声明。

```cpp
gneiss::property_path path{a_id, b_id};
auto status = gneiss::meta::write_path(root, path, gneiss::value{std::int64_t{5}});
```

验收时观察宿主上的 `set_a` 调用次数、`b` 的最终值和一个未参与编辑的兄弟字段。
成功时 `set_a` 调用一次并保留兄弟字段。内层 setter 拒绝时 `set_a` 调用零次；
外层拒绝时调用方收到该 setter 的错误。示例中的 setter 先检查再赋值。业务 setter
自行产生的副作用遵循其自身契约。若两个 getter 均为只读，读取链路仍成立，对应写入返回
`unsupported`。每个能力 View 的使用期由其所借用的候选或宿主限定。

## 实施步骤与退出条件

| 步骤 | 实施入口和责任 | 退出条件 |
| --- | --- | --- |
| 1. 原生值的构造与释放 | [any 实现](../../engine/src/core/meta/any.cpp)通过原生类型表取得大小、对齐、复制和析构操作。按值 getter 直接在目标内存构造；已有对象通过 `materialize` 或 `clone` 复制。 | 过度对齐且不可移动的 getter 结果可以读取；复制缺失返回 `unsupported`；移动赋值先释放旧拥有值，移出的持有者为空。 |
| 2. 属性绑定与权限 | [value_ref](../../engine/include/gneiss/engine/core/meta/value_ref.hpp)保存类型、地址和可选属性操作表。`property.bind` 与 `object_view.member` 都在绑定时确定宿主。 | 可寻址成员能直接编辑；带 setter 的引用 getter 默认只读借用，显式可写策略须返回稳定可写左值；按值 getter 产生独立拥有值；只读位置在编译期无 `set`。 |
| 3. 路径求值与提交 | [路径实现](../../engine/src/core/meta/resolve_path.cpp)逐层读取并保活候选；写入时沿可写借用直接下降，受 setter 约束的中间层复用 getter 的拥有值或复制借用值，子项成功后再整体提交。 | 显式操作与 `write_path` 的宿主结果一致；被拒绝的内层写入停止外层提交；需要从借用值复制独立候选且缺少复制能力时返回 `unsupported`。 |
| 4. 切换实际消费者 | JSON 与快照读取时保活 getter 返回值；解码整值使用替换语义。Prefab 路径覆盖保留未修改字段。编辑器按操作选择稳定位置或路径写入。 | 验证整值解码与局部路径写入各自的兄弟字段行为；运行编辑器和 Prefab 回归后，移除 `instance` 的父对象、属性回调及能力 View 的公开 `read/edit`。 |

步骤 1 至 4 已在本地完成。存储后来收敛为 `type_`、`address_` 和单一模式。
`empty`、`heap_owned`、`borrowed`、`const_borrowed` 决定析构责任及可写权限。
类型句柄保活冻结元数据；可写和只读借用都由调用方保活原对象。构造阶段失败由临时存储释放内存，
访问器异常沿现有执行边界传播。当前接口细节见[属性访问参考](../reference/reflection.md#属性位置)。

## 分层验收

| 层级 | 应观察的行为 | 回归入口 |
| --- | --- | --- |
| 值与借用 | 空值、拥有值和两种借用；原生复制独立性；对齐；借用覆盖拥有值时只析构一次；临时 `any` 的借用表达式无法编译；外部 registry 句柄释放后元数据仍可用。 | [instance_test.cpp](../../tests/engine/meta/instance_test.cpp) 的 `native_any` 与编译期断言 |
| 属性与能力 | 按值、直接成员和稳定引用三种读取结果；可写宿主上的受限属性仍须经过 setter；先借出实际对象，再绑定能力；候选离开作用域时没有隐式提交。 | 同一测试文件的 `bound_property_contract`、`property_handles`、`computed_properties` |
| 路径 | 空间上稳定的中间对象可通过 `resolve_path` 定位；按值中间层使用 `read_path/write_path`。未知字段保留 `not_found`，持久化路径对可变序列下标返回 `unsupported`。 | 同一测试文件的 `computed_properties`，含两层候选、setter 拒绝及异常退出后的活对象计数 |
| 业务 | 按值对象与容器的 JSON、快照往返，Prefab 局部覆盖，以及编辑器属性操作。区分保存原生候选与保存可持久化的 `gneiss::value`。 | [反射 JSON](../../tests/engine/meta/reflection_json_test.cpp)、[Prefab 覆盖](../../tests/engine/serialization/prefab_property_override_test.cpp)、[编辑器属性](../../tests/editor/reflected_property_panel_test.cpp) |

历史平台覆盖以[验收记录](../records/2026-11-25-plan131-meta-value-access.md)中的候选提交为准。
后续修改模板签名时，应重建相关模块、运行这些回归，并在新候选上重新记录结果。

## 两份草案的共同实施顺序

[值访问草案 §2.2、§11](../design/meta-value-access-v1.md) 定义共享权限，
[能力草案 §3、§13](../design/meta-capability-v1.md) 将其用于外部 Contract 的
`view_type<Access>`。两侧共用 `access_mode`。本版按以下顺序实施；
0.53.0 已选范围仍见[版本计划](VER-053-0.53.0-meta-access.md)。

1. **先收敛共享的权限签名。** 从 `basic_instance`、`basic_value_ref` 到 builtin View、通用
   Facade/View、外部 Contract 和显式实例化做一次贯通迁移。保留 `instance/const_instance`
   等调用方别名。逐项核对旧模板参数的实际含义，尤其是表达只读的布尔参数。
   以一个独立 Contract 编译验证 `view_type<access_mode::read_only>`、可写到只读的单向转换、
   只读 View 无写接口，以及纯类型能力可以省略 View。`any` 的权限从已有模式推导。
   该迁移改变 C++ 模板类型身份，需一致重编相关目标。本步已完成，见[共享权限与跨模块验收](../records/2026-11-25-meta-capability-access.md)。
2. **随后完成 PLAN-130 的模块验收。** 在同一适配声明下，让独立构建目标为同一模板族提供能力，
   从未注册类型解析到实际对象绑定并调用。分别检查 builtin 直接访问、静态能力以及两个冻结
   registry 的不同配置。再用已有资产快照消费者验证失败传播和资源寿命。
   能力发现、类型记录与 Ops 查询的验收清单由 [PLAN-130](PLAN-130-meta-open-capabilities.md)维护。
3. **按完整值访问草案验收。** 本轮覆盖下表中的内联存储、代理元素和显式原生值操作。

| 草案项 | 实施入口与通过条件 |
| --- | --- |
| `sequence.element(index)` 与 `vector<bool>` | 需要反射编辑代理元素时，从索引逻辑位置实现 get/set。用普通 vector、位代理和越界验证；代理每次访问重新检查索引，禁止借出代理地址。保留现有 `at()` 的真实借用语义。 |
| 小对象优化（SBO） | 先测代表性属性遍历的分配次数、句柄大小与耗时，比较堆实现和内联候选。只有尺寸、对齐及无异常迁移条件都满足时才内联；验证移动、析构、过度对齐及不可移动类型回退。草案的 32 字节是实验参数。 |
| 更多值构造、编辑与路径便利接口 | make/generate 构造原生拥有值，modify/modify_copy 复用位置写回规则，read_path/write_path 提供嵌套调用。消费式 setter 和额外持有路径的句柄保留原边界。 |

逐项实现、性能和平台证据见[两份草案实施验收](../records/2026-11-25-meta-v1-design-acceptance.md)。
