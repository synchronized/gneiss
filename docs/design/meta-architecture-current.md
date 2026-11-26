<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Meta 现状架构

本文面向需要维护反射内核、适配原生类型或编写反射消费者的开发者。源码基线为 2026-11-26 的 `1bf61bd7`。下文的接口属于引擎内部 C++20 层。完整接口行为见[反射参考](../reference/reflection.md)，两份原始方案分别见[开放能力草案](meta-capability-v1.md)和[值访问草案](meta-value-access-v1.md)。

## 1. 从一次字段编辑看对象关系

材质编辑器持有材质数据和注册表。它用 `view(registry, candidate)` 借用候选材质，经对象能力找到字段，经序列能力找到纹理槽，再经资产模块的引用能力写入 GUID。Meta 负责类型检查、定位和 setter 写回。材质合法性、撤销历史、文件保存和资产加载各由其业务模块承担。[材质编辑模型](../../editor/ui/panels/material_editor_model.cpp) · [资产引用能力](../../engine/include/gneiss/engine/asset/cap/reference.hpp)

```mermaid
flowchart TD
    R["registry_ref → type_registry_state"] -->|拥有| TR["type_record → property_record"]
    T["type"] -->|保活| R
    T -->|可选| TR
    T -->|原生类型| OPS["type_ops · 每个 T 的静态操作表"]
    I["instance / const_instance"] --> T
    I -->|借用地址| O["调用者的 C++ 对象"]
    F["能力 Facade"] --> T
    F --> B["选中的 binding&lt;C&gt;"]
    V["能力 View"] --> I
    V --> B
    L["value_ref · 字段或元素位置"] -->|借用宿主| O
    L -->|get| A["any · 只读借用或拥有读出的值"]
    A -->|try_borrow_const| I
```

读图时要区分两个寿命。复制 `type`、`property` 或能力视图可以保活其注册表；复制指向业务对象的视图只会复制借用。若要跨帧保存一个独立的 C++ 值，可以取得拥有型 `any`。若要稍后重新编辑原对象，则要保活或重新找到宿主，并重新解析字段路径。

## 2. 类型描述、注册与发布

| 对象 | 主要内容 | 所有者及用途 |
| --- | --- | --- |
| `type_ops` | C++ 类型 ID、GUID、大小、对齐、构造/析构/重定位/赋值操作、值转换、结构类别、表示能力及静态能力查询函数 | `detail::ops_of<T>()` 生成静态表。缺少某一生命周期操作的类型仍可描述，相应操作受限。 |
| `type_registry_state` / `registry_ref` | 注册记录、身份索引和冻结状态；`registry_ref` 是共享所有者 | 应用可使用默认表，工具和测试可建立独立表。同一原生类型能在不同表中携带不同配置。 |
| `detail::type_record` | GUID、C++ 类型 ID、Schema 版本、名称、字段记录及名字索引、对象操作、扩展元数据、枚举项和可选原生表指针 | 注册表拥有。冻结时合并继承字段、检查冲突并发布查询数据。 |
| `detail::property_record` | 字段 ID、名称、值类型 GUID、声明类型、访问策略、`property_ops` 和扩展元数据 | 归类型记录所有。`property_ops` 提供读取构造、借用、写入等具体入口。 |
| `meta::type` | `registry_`、`access_` 和 `record_` | 可复制查询句柄。原生描述与注册记录都可贡献类型信息。`registered()` 单独说明是否有记录。 |
| `property`、`property_range`、`type_range` | 注册表及记录位置或范围 | 遍历或定位已发布的描述；业务对象在 `property.bind(host)` 时才加入。 |
| `meta::metadata` | 按 C++ 类型键保存独立的不可变扩展值 | 类型、字段可承载领域元数据；复制集合时共享只读载荷，载荷中自带的借用由提供者管理。 |

具体布局见[原生操作表](../../engine/include/gneiss/engine/core/meta/ops/type_ops.hpp)、[类型句柄](../../engine/include/gneiss/engine/core/meta/type.hpp)及[注册表与记录实现](../../engine/src/core/meta/registry.cpp)。

典型注册顺序如下。

1. 用 `create_registry()` 建立隔离上下文，或由宿主选择 `default_registry()`。
2. `registration::type<T>(r)` 描述类型、基类和字段；`registration::enumeration<E>(r)` 登记显示项。对成员使用 `.property<&T::field>(id, name)`，对计算属性使用 `.property<&T::get, &T::set>(id, name)`；单向属性分别使用 `.readonly`、`.writeonly`。每个 builder 的 `commit()` 都要检查返回的 `error`。
3. 其他模块可在冻结前通过 `registration::extend_type<T>(r)` 给已有类型增补能力。`freeze(r)` 校验并发布整张表。例如派生类型所需的基类缺失时可补登记再冻结；重复字段名或字段 ID 会被拒绝。
4. 知道 C++ 类型时用 `resolve<T>(r)`，它能直接使用原生操作。只有运行时身份时用 `resolve(r, type_id)` 或 `resolve(r, guid)`；枚举已发布记录用 `registered_types(r)`。冻结前取得的原生句柄只携带当时可见的记录，发布后需要注册信息时重新解析。

`id()` 标识运行期类型，持久数据和跨进程协议使用明确约定的 GUID。`type::operator==` 包含注册表上下文；同一 C++ 类型来自不同表时，绑定实例仍会检查该上下文。普通值类型可直接反射。需要从多态基类找回真实类型的类使用 `object_type<T, Base>` 提供 `dynamic_ops()` 和完整对象地址，由 `meta::object::dynamic_type(r)` 解析。[注册入口](../../engine/include/gneiss/engine/core/meta/registration.hpp) · [动态对象](../../engine/include/gneiss/engine/core/meta/object_type.hpp)

## 3. 能力如何组织和发现

| 角色 | 代码形态 | 职责 |
| --- | --- | --- |
| Contract | 如 `meta::cap::sequence` | 能力身份及关联类型，指定 `ops_type`、`facade_type`，按需指定 `view_type<Access>`、`data_type`、`traits_type<T>`。共享同一 Ops 布局的两个 Contract 仍可独立查询。 |
| Traits / Model | 如 `sequence_traits<std::vector<E,A>>` 与 `capability_model<sequence, Traits>` | Traits 描述具体类型能做什么；Model 将带类型的访问编译为擦除类型后的操作表。 |
| Binding | `cap::binding<C>{ops, data}` | 将操作与本次绑定的可选配置放在一起。静态绑定有静态寿命；注册绑定随所属表的记录存活。 |
| Facade | 如 `sequence_facade`，继承 `type_capability_base<C>` | 持有类型和已选择的绑定，可查询元素类型等类型级信息。查询缺失时返回可判空的 Facade。 |
| View | 如 `basic_sequence_view<Access>`，使用 `type_capability_view_base<C, Access>` | 持有借用实例和绑定，操作具体对象。只读与可写权限由模板参数表达。纯类型能力可省略 View。 |

`type.capability<C>()` 是发现入口。`facade.bind(source)` 检查能力、类型与注册表后返回 `result<View>`；`source.capability<C>()` 将发现与绑定合为一步。成功后 View 复用所选绑定。查找成本取决于能力从哪里来。

- **内置槽位**。序列、映射、可选、引用、变体走 `type_ops::category` 的互斥类别；标量也在该类别中。表示能力有独立槽，可与结构能力并存。对象和枚举走专用元数据入口。这些查询无需遍历扩展集合。
- **静态扩展**。`static_capability_traits<T>` 可以直接声明条目。`capability_modules<T>` 列出参与组合的模块，各模块用 `capability_models<Module,T>` 贡献条目。装配器合并声明并检查重复 Contract。非内置条目生成 `query_static_capability(type_id)`：操作表只存查询函数，函数针对声明的能力比较类型键；没有这些条目时可以没有查询函数。各翻译单元须看到一致的适配声明。
- **注册扩展**。对于开放 Contract，原生查询未命中后才在当前 `type_record.extensions` 中按类型键查找 `capability_extension<C>`，取其 `binding`。这里的元数据使用顺序查找。两个 registry 给同一类型配不同 settings 时，各自持有配置。builder 先暂存，再在提交时合并；重复绑定、无效 Ops 或与原生能力冲突会报错，批次中的其他条目也不会部分发布。

### 八项内置能力的主要接口

| Contract | 类型查询或实例操作 | 使用场景 |
| --- | --- | --- |
| `object` | Facade 的 `properties()`、`find_property()`、`base_type()`、`construct()`；View 的 `member(id/name)` | 发现字段，再取得某个宿主上的逻辑位置。 |
| `enumeration` | `entries()` | 枚举项名称和值；未登记显示项的原生枚举可返回空范围。 |
| `sequence` | `element_type()`、`is_fixed_size()`、`has_identity()`；View 的 `size()`、`element(i)`、`at(i)`、`find(guid)`、`resize(n)` | 固定数组、vector 和代理元素；按类型提供身份或变长操作。 |
| `associative` | `element_type()`；View 的 `size()`、`find(key)`、`insert(key)` | 通过字符串键访问映射值。 |
| `optional` | `element_type()`；View 的 `has_value()`、`get()`、`ensure()`、`reset()` | 区分未设置和已有值，按模型支持构造或清空。 |
| `reference` | `element_type()`；View 的 `has_value()`、`get()`、`assign()` | 访问引用目标；取出的实例遵循目标寿命。 |
| `variant` | `alternative_count()`、`alternative(i)`、`names()`；View 的 `index()`、`value()`、`select(i)` | 查询候选类型和活动分支；切换后旧分支借用失效。 |
| `representation` | Facade 的 `encode(source, consume)`、`decode(read, consume)` | 自定义值与其表示间转换，回调同步消费临时表示或候选。 |

领域能力仍由领域定义。例如 `asset::cap::reference` 提供资产目标类型和 GUID 读写，`serialization::cap::reference_snapshot` 提供引用快照语义。消费者应按需要的语义选择 Contract。[能力实现目录](../../engine/include/gneiss/engine/core/meta/cap) · [能力装配](../../engine/include/gneiss/engine/core/meta/cap/binding.hpp)

### 例一：未注册的 vector 使用 sequence

```cpp
#include <gneiss/engine/core/meta/cap/sequence.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>
#include <gneiss/engine/core/meta/view.hpp>
#include <vector>

gneiss::error set_first_bit(std::vector<bool>& bits) {
  namespace m = gneiss::meta;
  auto source = m::view(bits);
  auto sequence = source.capability<m::cap::sequence>();
  if (!sequence) return sequence.error();
  auto first = sequence->element(0);
  if (!first) return first.error();
  return first->set(true);
}
```

这里按 `std::vector<E,A>` 的模型装配，调用方无需为每种元素注册。普通 vector 的 `at(i)` 可返回借用实例；位代理没有 `bool*`，因此 `vector<bool>` 通过 `element(i)` 读取拥有型 bool 或写回单个位。位置保存容器和下标，重新分配后会再次定位；缩容后越界返回 `not_found`，插入或重排可能改变该下标对应的元素。[序列模型](../../engine/include/gneiss/engine/core/meta/cap/sequence/model.hpp) · [容器用例](../../tests/engine/meta/container_test.cpp)

### 例二：在一个 registry 中增补带配置的能力

以下为[跨模块测试夹具](../../tests/engine/meta/capability_fixture.hpp)中的类型。第一个模块登记宿主类型，第二个模块只需知道宿主和 Contract。传入的 `7` 是这一条绑定的数据。

```cpp
#include "capability_fixture.hpp"
#include <gneiss/engine/core/meta/registration.hpp>

gneiss::error configure(const gneiss::meta::registry_ref& r) {
  namespace m = gneiss::meta;
  using namespace capability_test;
  auto status = m::registration::type<capability_subject>(r)
                    .name("capability_subject").guid(capability_subject::type_guid).commit();
  if (status.failed()) return status;
  status = m::registration::extend_type<capability_subject>(r)
               .capability<probe_contract<3>>(7).commit();
  if (status.failed()) return status;
  return m::freeze(r);
}
```

实际 API 的拼写是 `.capability<C>(data)`。同一 builder 也支持指定 Model 或传入具体 Ops 和配置。目标尚未登记时提交返回 `not_found`；已冻结时返回 `invalid_state`。模板族若要始终拥有能力，可由不同模块分别提供 `capability_models` 偏特化，并在集成处选择模块列表。[跨表与冲突用例](../../tests/engine/meta/type_ops_test.cpp)

## 4. 三种值对象与属性位置

| 拿到的对象 | 内部结构与所有权 | 调用方应使用的 API |
| --- | --- | --- |
| `basic_instance<Access>`，别名 `instance`、`const_instance` | `type` 加真实地址，借用一个活对象。`view(r, lvalue)` 保留源的 const 属性，拒绝临时对象。 | `try_cast<T>()` 精确匹配原生类型；`read_value()`、`assign()` 做受支持的值读写；`capability<C>()` 访问结构。 |
| `meta::any` | 只移动；保存 `type_`、`address_`、模式和 32 字节内联缓冲。可以拥有值，也可以保存可写或只读借用。 | `make<T>` 就地构造，`generate<T>` 从工厂构造，`borrow` 包装实例，`materialize` 或 `clone` 显式取得独立值。通过左值的 `try_borrow()`、`try_borrow_const()` 临时访问。 |
| `basic_value_ref<Access>`，别名 `value_ref`、`const_value_ref` | 保存类型、宿主/目标地址，以及属性绑定或序列操作与下标。描述可重新读取和写入的位置。 | `get()` 返回 `result<any>`；真实可读地址优先只读借用，按值 getter 和位代理构造拥有值。`copy()` 取得独立值，`set()` 写回宿主，`try_borrow()` 只在可直接写时成功。 |
| `gneiss::value` | 引擎约定的值种类，由 `kind()` 和载荷表达；覆盖数值、GUID 等通用数据。 | 作为 `read_value()`、`read_path()` 的结果或 `write_path()` 的输入。任意原生 C++ 类型的生命周期由 `meta::any` 表达。 |

`any` 对外报告 empty、owned、borrowed、const_borrowed。内部将 owned 分成 inline 和 heap：只有大小至多 32 字节、对齐不超过 `max_align_t` 且有不抛异常重定位操作时才内联。移动后源置空，释放时按模式销毁。生命周期操作取自类型的 `type_ops`；从拥有型 any 借出的地址不能跨其移动或销毁使用。原生构造或复制抛出的 C++ 异常会传播。[any 声明](../../engine/include/gneiss/engine/core/meta/any.hpp) · [存储实现](../../engine/src/core/meta/any.cpp)

### 嵌套 getter/setter 的写回

假设宿主有属性 `a`，其 getter 按值返回子对象，子对象又有属性 `b`。以下调用各自承担不同责任。

1. `object_view.member("a")` 得到 `result<value_ref>`。对该位置 `get()` 得到拥有子对象的 any。借出子对象并修改 `b` 后，改动首先落在这个候选里；显式调用外层位置的 `set(candidate.try_borrow_const())` 才会触发宿主的 setter。
2. 若已持有字段 ID 路径，直接用 `write_path(root, path, input)`。它对可写借用就地递归；遇到计算属性则持有候选，先写最内层，再逐层调用 setter。某一层只读或拒绝值时，错误沿调用链返回。独立候选的复制遵循原生 C++ 语义，共享引用目标和用户 setter 的外部副作用没有深拷贝回滚保证。
3. 只读展示用 `read_path(root, path)`，它在递归期间保活中间 getter 的值。需要长期定位的调用方保存宿主身份与路径。`resolve_path` 返回位置，要求每个中间节点可借用；按值返回的中间层应走 `read_path/write_path`。

单层编辑也可用 `location.modify(fn)`：若有可写借用就地执行，否则走候选写回。`modify_copy(fn)` 始终先准备独立候选，回调成功才调用 `set`。因此直接借用上已经发生的写入，在回调报错时仍可能可见。View 基类只绑定活实例，计算属性的提交规则集中在位置和路径层。[位置实现](../../engine/include/gneiss/engine/core/meta/value_ref.hpp) · [路径递归](../../engine/src/core/meta/resolve_path.cpp) · [嵌套 setter 用例](../../tests/engine/meta/instance_test.cpp)

路径步骤支持 `property_id`、字符串映射键、序列下标及元素 GUID。启用 `persistent=true` 时，可变长序列拒绝位置下标；需要跨重排寻址应由模型提供稳定元素身份。字段显示名称可以用于即时 `member(name)`，结构路径使用字段 ID。[路径入口](../../engine/include/gneiss/engine/core/meta/resolve_path.hpp)

## 5. 文件结构与包含边界

以下路径相对于 `engine/include/gneiss/engine/core/meta/`。读头文件时，可从“调用方现在持有什么”选择入口。

```text
meta/
  registry_fwd.hpp, registry.hpp             注册表所有权、创建、冻结、类型范围
  registration.hpp, type_definition.hpp      类型/枚举/扩展 builder、登记描述
  type.hpp, type_types.hpp, metadata.hpp     类型句柄、结构类别、枚举项、扩展容器
  object.hpp, object_type.hpp                多态对象协议、CRTP 动态类型实现
  property.hpp                              字段句柄、访问策略、字段范围
  access_mode.hpp, instance.hpp              读写权限和已擦除的对象借用
  any.hpp, value_ref.hpp                     拥有/借用值和字段/元素位置
  resolve.hpp, view.hpp                      从原生 T 装配描述、从左值创建实例
  resolve_path.hpp                          路径定位及读写入口
  ops/
    ops_fwd.hpp, type_ops.hpp                声明、每个 T 的静态表与模型装配
    scalar_ops.hpp, value_ops.hpp            标量操作、整体值转换
    object_ops.hpp, property_ops.hpp         对象构造与基类转换、字段访问函数
  cap/
    binding.hpp, type_capability.hpp         绑定与模型组合、Facade/View 基类
    object.hpp, enumeration.hpp              从类型元数据取得对象/枚举能力
    <能力名>.hpp                             调用入口，定义该能力的 Facade/View
    <能力名>/contract.hpp                    Contract 和擦除后的 Ops 约定
    <能力名>/model.hpp                       Traits、原生适配及 Ops 生成
```

最后三行的分层适用于 `sequence`、`associative`、`optional`、`reference`、`variant` 和 `representation`。持有擦除句柄的代码只包含 `type.hpp` 或 `instance.hpp` 及实际调用的能力头；添加原生容器适配时包含相应模型头。`view.hpp` 和 `resolve.hpp` 需要装配原生 T，因而通过 `type_ops.hpp` 引入模型。这样可以在一个目录内维护某项能力，同时控制包含方向。[头文件目录](../../engine/include/gneiss/engine/core/meta) · [头文件依赖验收](../records/2026-11-25-meta-v1-design-acceptance.md)

| 实现或消费者 | 修改时从哪里读 |
| --- | --- |
| 注册与查找 | [registry.cpp](../../engine/src/core/meta/registry.cpp) 包含记录布局、冻结索引、类型及属性查询；[object.cpp](../../engine/src/core/meta/object.cpp) 负责多态对象的实际类型入口。 |
| 擦除后的访问 | [instance.cpp](../../engine/src/core/meta/instance.cpp) 实现实例、字段和多项能力的运行时访问；同目录的 `instance_access.hpp`、`temporary_value.hpp` 属于实现辅助。 |
| 值存储和递归 | [any.cpp](../../engine/src/core/meta/any.cpp) 管理原生值生命周期；[resolve_path.cpp](../../engine/src/core/meta/resolve_path.cpp) 管理嵌套读写时的临时值。 |
| 序列化 | [结构遍历](../../engine/src/core/serialization/traversal.cpp) 消费类型能力与位置，按调用上下文处理读写；格式策略归序列化模块。 |
| Editor 与资产 | [反射属性编辑器](../../editor/ui/panels/reflected_property_editor.cpp) 根据能力选择控件；[loose 构建器](../../tooling/src/build/loose_build.cpp) 遍历对象和序列，经资产引用能力收集依赖 GUID。 |
| 行为验证 | [注册表边界](../../tests/engine/meta/type_registry_boundary_test.cpp)、[静态与注册能力](../../tests/engine/meta/type_ops_test.cpp)、[位置与路径](../../tests/engine/meta/instance_test.cpp)、[代理容器](../../tests/engine/meta/container_test.cpp) 分别覆盖上述边界。 |

## 6. 对照 V1 草案定位当前代码

| 阅读草案时看到的设计 | 在当前实现中查找 |
| --- | --- |
| 值访问草案中的 `any::life_` 与独立 `lifecycle_ops` | 构造、复制、析构和重定位入口已并入 `type_ops`。从 `any::type_` 可到达这张表；小对象优化的实际选择条件见第 4 节。 |
| 开放能力草案中的 `query_capability`、`query_list` | 对应 `type_ops::query_static_capability` 和 `cap::binding_detail` 中的模板展开。能力列表用于编译期组合，运行期保留查询函数；内置槽、静态扩展和注册扩展的分派路径见第 3 节。 |
| 上层按路径编辑，底层显式管理候选值 | 当前可调用的上层入口是 `read_path` 和 `write_path`。需要自行控制候选寿命和提交时机时，组合 `property.bind`、`value_ref.get/set` 和 `any.try_borrow`。两种用法共享字段访问策略。 |
