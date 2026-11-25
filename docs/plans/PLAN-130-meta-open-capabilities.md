<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# PLAN-130 Meta 开放能力系统 V1

2026-11-25，设计草案。基于用户提供的《Gneiss Meta — Open Capability System V1》和后续设计讨论，属于
[下一轮架构重构](PLAN-129-next-architecture-baseline.md)的候选工作。本文接口、示例和验收均为计划。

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

1. 在 `type_ops` 增加自定义静态能力条目。条目保存 Contract key 和静态绑定引用。
   builtin 查询继续直接使用现有字段。查询自定义能力时先查静态条目，再查当前类型记录的注册绑定。
   首版可用短数组线性查找，绑定后 view 直接使用选定的记录。
2. 每个模块以 `capability_models<Module, T>` 声明适用于 `T` 的 `provides<C, Model>` 列表。
   一个模板偏特化可覆盖整个模板族。集成层一次性选定模块并汇总列表，`ops_of<T>()` 只装配可见贡献。
   同一个 `<C, T>` 由两个模块提供时编译失败。使用同一 Meta 类型体系的目标共享模块配置，
   通过多编译单元用例验证头文件可见性与实例化一致性。配置的具体落点由原型验证，
   需要同时维持 Meta 核心的依赖方向和现有 `resolve<T>()` 调用入口。
3. 冻结前允许模块扩展已存在的类型记录。注册入口按 Contract 校验重复登记、与原生能力的冲突及操作有效性。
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

配置能力由应用在类型声明之后、冻结之前登记。以下例子使用两份 registry 各自的配置。
冻结后，应用通过 `resolve<Matrix>(registry).capability<editor::cap::inspector>()` 读取；
按 ID 或 GUID 查询到同一注册记录时应能看到相同能力。

```cpp
auto added = builder.extend_type<Matrix>().add_capability<editor::cap::inspector>(
    make_matrix_inspector_binding(settings));
if (!added)
  return added.error();
```

正常关闭时调用方结束视图使用，再销毁目标对象。Facade 或 View 可能继续保活冻结元数据，
所以 registry 配置的析构以最后一个保活句柄释放为准。

## 实施阶段与退出条件

| 阶段 | 实施 | 退出条件 |
| --- | --- | --- |
| 1. 验证接入边界 | 核对原生类型解析、按 ID/GUID 的类型句柄、builder 错误传播及属性代理的访问协议。验证模块配置的编译边界。 | 确定静态贡献配置位置及同一注册记录的原生描述来源。需要改变长期模块边界时先完成 ADR 评审。 |
| 2. 静态链路 | 加入 Contract 查询、静态贡献和绑定。以实际 `asset::ref<T>` 消费为入口，接入直接实例和代理。 | 未注册模板类型可查询、绑定和读写；两个模块能给同一模板族贡献不同能力。 |
| 3. 注册链路 | 加入冻结前扩展和配置所有权，用 Matrix inspector 验证配置隔离。 | 重复或冲突失败后构建器状态一致，冻结后查询只读，两份 registry 独立生效。 |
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
- 类型记录的存储方式。比较复用内部保留的 extension 机制与独立冻结存储，
  以能强制校验、保持同一事实的唯一所有者和避免增加查找层数为准。
- Facade 和 View 的共享代码。先从 Asset Reference 与 Matrix inspector 提取实际重复逻辑，
  再决定是否需要公开基类，以及直接 Ops 登记是否仅作为内部扩展接口。
