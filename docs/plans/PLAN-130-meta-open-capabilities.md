<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# PLAN-130 Meta 开放能力系统 V1

2026-11-25，实施中。基于用户提供的《Gneiss Meta — Open Capability System V1》和后续设计讨论，属于
[下一轮架构重构](PLAN-129-next-architecture-baseline.md)。已接入类型级查询、静态模块贡献与
随类型登记的配置绑定。下文完整 API 和领域适配仍为计划。

## 基线与交付范围

当前 [Meta 类型查询](../reference/reflection.md#capability-绑定实例)已支持
`resolve<T>() → type.capability<C>() → bind(instance)`。原生 `std::vector<T, A>` 从
`sequence_traits` 生成共享操作表，无需逐个注册，容器视图通过原生类别取得操作。
类型注册也已有冻结扩展数据入口。固有表示转换遵循 [ADR-127](../decisions/ADR-127-static-representation.md)。

V1 交付用户定义的能力契约、静态模板适配、多个模块对同一模板族的静态贡献，以及每个冻结 registry
独立的带配置能力。类型和实例查询沿用现有入口。保留 builtin 类别和操作表的直接访问，
包括 sequence 和 representation。范围限于同一构建体系下的 C++20 原生 Meta 扩展。
独立插件 ABI、热卸载、全局可变 provider、运行时模板实例化、C ABI 改造和 builtin 存储迁移留待后续设计。

## 查询与适配契约

| 角色 | 责任 |
| --- | --- |
| Contract `C` | 定义能力身份及关联的 Ops、Facade、可选 View 和 Data。相同 Ops 布局可以被多个 Contract 使用。 |
| Traits 与 Model | Traits 描述具体类型的强类型操作。Model 验证签名并生成不可变的擦除操作表。简单适配可直接由 Model 提供。 |
| 绑定记录 | 关联 Ops 与可选的类型级数据。静态绑定共享，注册级绑定和配置由冻结类型记录持有。 |
| Facade | 从类型查询取得绑定，提供类型级操作和可选实例绑定。 |
| View | 持有已选绑定和实例借用，提供领域操作并保留读写权限。元素访问复用现有失效规则。 |
| Meta 内部访问层 | 负责按 Contract 查询、检查类型和上下文，以及接入实例读取、编辑和写回。 |

自定义 Contract 提供 `C::ops_type` 和 `C::facade_type`。需要绑定实例时再声明
`C::view_type<Mutable>`，需要配置时声明 `C::data_type`。保留现有 builtin facade 作为查询模板参数，
由查询模板根据关联类型选择返回 facade 或沿用现有构造。实例便捷入口复用类型查询和绑定。
必要操作须在静态生成或注册时验证，可选操作缺失时返回 `unsupported`。

运行时键基于 Contract 的进程内类型身份。具体类型身份与能力身份分别参与匹配。
模板 Contract 的具体特化各有独立身份。跨目标键一致性按仓库现有支持边界验证，
稳定序列化标识及跨版本能力协商留待独立协议。

## 存储、装配与所有权

1. 原生 `type_ops` 保留 builtin 字段，并提供自定义静态能力查询。优先原型验证附件的
   `query_static_capability(type_id)`。该函数由模块贡献列表展开，在运行时逐项匹配 key，
   直接返回静态绑定地址，原生描述只保存查询函数指针。builtin 查询继续直接使用现有字段。
   自定义能力先查原生描述，再查当前冻结 `type_record` 上的注册绑定。
2. 每个模块以 `capability_models<Module, T>` 声明适用于 `T` 的 `provides<C, Model>` 列表。
   一个模板偏特化可覆盖整个模板族。集成层一次性选定模块并汇总列表，`ops_of<T>()` 只装配可见贡献。
   同一个 `<C, T>` 由两个模块提供时编译失败。使用同一 Meta 类型体系的目标共享模块配置，
   通过多编译单元用例验证头文件可见性与实例化一致性。配置的具体落点由原型验证，
   需要同时维持 Meta 核心的依赖方向和现有 `resolve<T>()` 调用入口。
3. 冻结前通过现有类型 builder 随类型登记能力。注册入口按 Contract 校验重复登记、与原生能力的冲突及操作有效性。
   失败沿用 builder 的错误传播规则，写入前完成检查。通过类型记录持有配置及其析构协议，
   避免通用 `extension<T>()` 写入绕过能力校验。同一具体类型在不同 registry 可以拥有独立配置。
4. Facade 持有类型上下文，View 持有实例及对应元数据上下文。绑定时校验实例有效性、精确类型、
   registry 身份和实际访问权限，再传递已解析的绑定。复制与移动后均需保证指针与保活状态一致。
   对象继续由调用方持有。冻结记录可并发读取，业务对象写操作遵循现有线程边界。

属性代理的读写使用现有 `instance_access` 协议。只读实例只产生只读视图。
可写句柄仍需检查实际权限和操作支持。写入经过现有候选值与 setter 提交流程，
保持拒绝写入时的对象状态。查询缺失返回空 Facade，绑定保留现有 `result<View>` 错误粒度；
覆盖无效源、不可访问代理、类型或上下文不匹配。

## 拟议调用流程

以下是目标接口示意。Asset 模块维护 Contract、默认模型与模板贡献，调用方沿用原生 Meta 入口。

```cpp
template<class Asset>
struct meta::cap::capability_models<asset_module, asset::ref<Asset>> {
  using type = meta::cap::capability_list<
      meta::cap::provides<asset::cap::reference, reference_model<Asset>>>;
};

auto type = meta::resolve<asset::ref<Texture>>(registry);
auto reference = type.capability<asset::cap::reference>();
if (!reference)
  return error::unsupported;

auto view = reference.bind(meta::view(registry, texture_ref));
if (!view)
  return view.error();
return view->set(asset_id);
```

配置能力由应用在冻结前随类型登记。以下流程在两份 registry 中分别提交各自的配置。
冻结后，应用通过 `resolve<Matrix>(registry).capability<editor::cap::inspector>()` 读取；
按 ID 或 GUID 查询到同一注册记录时应能看到相同能力。

```cpp
auto status = meta::registration::type<Matrix>(registry)
    .capability<editor::cap::inspector>(settings)
    .commit();
if (status.failed())
  return status;
```

正常关闭时调用方结束视图使用，再销毁目标对象。Facade 或 View 可能继续保活冻结元数据，
所以 registry 配置的析构以最后一个保活句柄释放为准。

## 实现规格

以下签名是实现草案。先核对当前 builder 的返回约定和内部类型名，再落到源文件。

### Contract 与绑定表示

```cpp
template<class C>
concept capability_contract = requires {
  typename C::ops_type;
  typename C::facade_type;
};

template<class C>
struct capability_binding {
  typename C::ops_type ops;
  [[no_unique_address]] capability_data_t<C> data;
};

// 归冻结 type_record 所有，以内部保留的扩展类型持有。
template<class C>
struct capability_extension {
  capability_binding<C> binding;
};
```

`capability_data_t<C>` 在没有 `data_type` 时解析为空类型。先完成 Contract 声明，Facade 和
View 可以前置声明。查询实例化时检查 Facade 构造和返回签名，绑定实例化时才检查 View。
这样基类在实例化时无需访问尚未完成定义的派生类。Contract 的规范类型为 `remove_cvref_t<C>`。
编译期按 Contract 类型去重；运行时验证现有类型身份机制在支持的模块间一致。

查询得到的擦除指针只通过匹配 Contract 的内部入口还原。原生查询指向 Model 生成的静态绑定。
注册查询指向所属 `type_record` 的 `capability_extension<C>::binding`。外层扩展用于区分
注册载荷与普通元数据。Facade 和 View 缓存同一种只读绑定指针，并通过类型或实例句柄保活。
配置按值移动到冻结记录，若确需引用外部状态，由能力作者显式选择所有权类型。

### 静态装配算法

1. 集成配置向类型构造器提供固定模块列表。各模块以 `capability_models<Module, T>` 返回
   `capability_list<provides<C, Model>...>`，默认列表为空。支持类型所有者以自己的模块贡献。
2. `ops_of<T>()` 规范化 `T`，展开每个模块的列表并拼接。检查 Contract 类型唯一、
   Model 声明的目标类型准确、生成的 Ops 类型匹配且必须操作有效。
   模块用约束筛除不支持的类型，显式贡献但生成失败时给出编译诊断。
3. 为启用项生成查询函数，逐项匹配 key 并返回对应 Model 的静态绑定。空列表可省略查询入口。
   原生类别和 representation 字段继续由现有生成逻辑初始化，保留其特化和错误语义。
4. `resolve<T>()` 和 `view(T&)` 使用同一个描述。按 ID/GUID 查询已注册类型时，
   从冻结记录关联到构建该记录时选定的原生描述。原型须确认已有记录是否保存了该关联，
   以及仅有 schema 的记录应如何保持可查询。

第 1 阶段用两个独立目标和两个编译单元验证这一步。模板特化必须在首次实例化前可见。
应用特有模块若无法安全进入整个构建共享的配置，则该模块先走注册级路径，并记录实际限制。
如果最终必须让类型描述携带配置身份，单独评审跨目标的类型相等、缓存和注册行为。

### 查询与实例绑定

```cpp
template<class C>
auto type::capability() const {
  if constexpr (cap::capability_contract<C>)
    return typename C::facade_type{*this};
  else
    return C{*this};
}
```

自定义 Facade 构造时调用内部 `find_binding<C>(type)`，把类型句柄和已解析的记录一起保存。
生命周期检查属于公共入口。View 构造入口由绑定代码控制，保证 View 中的记录来自对应 Type。
使用 `bind(source)` 时依次检查有效源、能力存在、精确类型和 registry 身份及访问权限。
预期沿用 `invalid_state`、`unsupported`、`invalid_argument` 的现有语义；
代理的访问校验须与现有容器绑定的归类一致。仅类型级 Contract 不提供实例查询重载。

View 的读取操作在现有读取访问回调内使用已选 Ops。写入通过现有编辑入口处理直接对象或候选值，
代理由 setter 提交。可写 View 的 `can_set()` 同时考虑实际权限和对应操作是否存在。
禁止把代理临时值的地址保存到 View 或暴露给调用方。移动时清空源绑定指针，
或者采用与现有类型句柄一致的保活移动语义，并覆盖移动后对象的判空行为。

### 注册与失败原子性

首版在现有 `type_builder<T>` 上增加链式 `capability<C>(...)`，返回 builder 引用。
无配置的 Contract 可以省略参数。有配置的 Contract 接收其配置值。默认 Model 根据 `<C, T>`
生成 Ops，调用方也可以显式选择 Model。

```cpp
type_builder.capability<C>();
type_builder.capability<C>(settings);
type_builder.capability<C, CustomModel>(settings);
```

Model 和 `T` 的匹配在编译期检查。登记入口检查 builder 状态、必要 Ops、暂存项中的重复
Contract 和原生冲突，按现有错误传播规则保留首个错误。绑定及其自有配置暂存在 builder，
由 `commit()` 随类型定义一起发布。任何一项失败时，整条类型记录均不发布。
冻结时验证记录全部满足查找约定，并禁止通用扩展写入伪造的 capability 记录。
若复用通用 extension，使用内部保留载荷以及独立的校验入口。以 registry 构建现有机制处理
分配失败和错误传播，并验证重复扩展后的记录内容。显式 Ops 入口能绕过强类型 Model 的签名检查，
因此实现先限制在可信内部接口，由真正的外部用例决定是否公开。

若实际接入需要 Math 先声明 Matrix，再由 Editor 模块独立补 inspector，则增加只扩展能力的入口。

```cpp
auto status = builder.extend_type<Matrix>()
    .capability<editor::cap::inspector>(settings)
    .commit();
if (status.failed())
  return status;
```

`extend_type<T>()` 要求目标记录已存在且 registry 仍可构建。扩展 builder 暂存贡献，
提交时检查目标记录、现有绑定与整批暂存贡献，复用随类型登记的校验和载荷。
任何一项失败时，目标记录保留原内容。应用在所有模块扩展提交后冻结 registry。

### 两个适配的接口细节

Asset Reference 首轮只需要目标类型、读取标识和可选写入。类型级查询将所属 registry 传给
`resolve<Asset>()`，标识为空时按业务值处理。Model 校验强类型读取签名，只在适配支持写入时
生成写操作。复用现有 Asset Reference 的错误和所有权语义，并以实际消费点验证调用流程。

```cpp
struct reference_ops {
  meta::type (*target_type)(const meta::registry_ref&);
  guid (*get)(const void*);
  result<void> (*set)(void*, guid);
};
```

上例中的地址仅在 Meta 访问回调内部使用。Matrix Inspector 用同一组只读函数指针和两份
分别归所属 `type_record` 持有的配置验证隔离。Facade 可读取绑定的配置，实例操作在访问回调内
把同一份配置传给 Ops，例如 `binding.ops.inspect(object, binding.data)`。使用可观测的配置析构
和拒绝登记用例检查保活与失败路径。

### 文件归属

| 位置 | 变更范围 |
| --- | --- |
| Meta 类型和实例头 | 查询入口、关联类型约束、访问对接。 |
| Meta 原生操作表与内部生成 | 静态贡献汇总、记录引用、构建配置一致性。 |
| Meta 注册构建与冻结记录 | 类型扩展、冲突校验、持有带配置绑定。 |
| Asset 模块 | Reference Contract、模板适配及实际消费者。Meta 核心保持现有依赖方向。 |
| Meta 与 Asset 测试 | 独立编译单元、错误和生命周期，以及现有 builtin 行为回归。 |

文件数量由实际依赖决定。优先把查询、绑定和记录所有权集中于已有组件；
只有在两个适配中出现重复且职责稳定时再提取公共层。

## 实施阶段与退出条件

| 阶段 | 实施 | 退出条件 |
| --- | --- | --- |
| 1. 验证接入边界 | 核对原生类型解析、按 ID/GUID 的类型句柄、builder 错误传播及属性代理的访问协议。验证模块配置的编译边界。 | 确定静态贡献配置位置及同一注册记录的原生描述来源。需要改变长期模块边界时先完成 ADR 评审。 |
| 2. 静态链路 | 加入 Contract 查询、静态贡献和绑定。以实际 `asset::ref<T>` 消费为入口，接入直接实例和代理。 | 未注册模板类型可查询、绑定和读写；两个模块能给同一模板族贡献不同能力。 |
| 3. 注册链路 | 接入现有类型 builder 的链式登记和配置所有权，用 Matrix inspector 验证配置隔离。出现独立模块接入需求时再增加 `extend_type<T>()`。 | 登记失败时无部分发布，冻结后查询只读，两份 registry 独立生效。 |
| 4. 集成与收尾 | 接通实际消费者，删除原型中的重复查询、临时绕行及无实际用途的基类。按实现同步参考文档和示例。 | 消费者通过统一入口完成初始化、操作、失败处理和关闭。完成回归与构建验证，记录未覆盖平台。 |

## 验收清单

- [ ] 原生序列保持未注册 vector、数组和元素借用行为。检查 builtin 类型查询和遍历未进入自定义 key 查找。
- [ ] 未注册的模板类型通过 `resolve<T>()` 与 `view(T&).type()` 查到同一静态能力。
  两个模块贡献可共存，同一静态 Contract 冲突能得到编译诊断。
- [ ] 两个 Contract 共用 Ops 布局仍可独立查找。仅类型级能力可查询，实例绑定入口受约束。
- [ ] 绑定后重复调用只使用已选操作表。覆盖空实例、错误类型、跨 registry、只读和可选写操作缺失。
- [ ] 覆盖直接实例、属性代理读写和 setter 拒绝。维持已有序列元素借用和失效规则。
- [ ] 覆盖独立 registry 配置、已注册类型的各解析入口、重复与原生冲突、冻结保护和配置析构。
  验证 Facade、View 复制和移动后的元数据保活。
- [ ] 多编译单元共享能力配置和类型身份。对已有支持的动态链接目标验证跨模块查询。
- [ ] 按 [构建指南](../guides/building.md)与[测试维护指南](../guides/testing.md)运行 Meta、Asset、
  序列化和相关编辑用例。验证 Windows Clang Debug、MSVC 及 Emscripten 的适用范围，并记录实际覆盖项。

## 开工前待确认项

- 模块配置接入点。优先验证能否由集成层提供统一候选集合，同时维持现有无显式配置的 `resolve<T>()`。
  如果构建边界要求把配置身份引入类型描述，先评审其对现有调用点和跨模块身份的影响。
- 类型记录内的载荷实现。优先复用现有 extension 容器，验证能否使能力载荷与写入接口保持内部私有、
  强制执行登记校验。必要时使用 `type_record` 内的专用冻结存储。
- Facade 和 View 的共享代码。先从 Asset Reference 与 Matrix inspector 提取实际重复逻辑，
  再决定是否需要公开基类，以及直接 Ops 登记是否仅作为内部扩展接口。

## 首个实施切片

- 两个模块在同一类型的适配头约定下贡献静态能力。类型描述只保存生成的查询函数。
  已验证同一测试目标内两个编译单元从 `resolve<T>()` 和 `view(T&)` 查询到同一静态绑定；
  独立构建目标之间的模块配置仍待验证。
- 随类型登记复用现有冻结元数据容器。能力载荷是类型内部保留的扩展类型，
  能力侧通过只读绑定访问，builder 在暂存阶段拒绝重复与原生冲突。
- 当前实际 `asset_ref<T>` 是 `ref<T>` 的别名。附件中的 GUID 读写形状仅作为协议示例。
  领域接入应先核对实际强引用、URI 与资产解析流程，再决定 Contract 的方法和写回行为。

## 发现与绑定基础

- 先完成共用协议，再接领域适配。`static_capability_traits<T>` 可声明类型所有者的静态能力，
  和 `capability_models<Module, T>` 一起装配，重复 Contract 使用同一套编译期检查。
- `type_capability_base<C>` 负责查询、保活和绑定校验。
  `type_capability_view_base<C, Mutable>` 接收已校验的实例与绑定，复用查询时选定的 Ops 和配置。
  无 View 的 Contract 只参与类型查询。绑定沿用 `result<View>`，记录不匹配会保留错误原因。
- 现有 builtin 使用直接操作表。自定义 View 可以通过受保护的读写回调访问擦除值。
  直接对象可就地修改。属性代理先读取并构造候选，修改成功后通过 setter 提交。
  Meta 测试已验证直接借用、代理读写和 setter 拒绝时保留原值。

## 下一条领域接入

先验证资源引用的快照捕获。以 [现有资产引用适配](../../engine/include/gneiss/engine/resource/asset_serialization.hpp)
和 [序列化快照捕获](../../engine/src/core/serialization/value.cpp) 为接入点，用实际资产的强引用和
URI 验证能力查询、绑定与读取。保持字段策略的覆盖顺序、空引用和无效 URI 的既有语义。
写入测试使用现有资源解析上下文返回的强引用，按现有类型检查及 setter 规则提交。
原型需要确认能力应绑定资产对象还是引用槽位，并以实际调用复杂度和生命周期决定边界。
