<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Meta 核心对象与实现设计

本文描述 Gneiss 引擎内部 C++20 反射系统在 `1bf61bd7` 的实现。先按对象说明可调用的 API，再展开注册表、记录和操作表的组成，最后以嵌套属性编辑说明它们怎样协作。表中的签名省略命名空间、引用限定和部分模板约束；影响权限、所有权或错误处理的区别单独列出。

## 1. 对象之间传递什么

以材质的纹理槽为例：编辑器拥有材质，`view(r, material)` 借用它；`capability<cap::object>()` 提供字段访问，`member("textures")` 得到字段位置。若该位置可借用，序列视图可直接定位一个槽；若 getter 按值返回整个序列，就需要保活候选值并在修改后提交。Meta 管理这段访问和提交过程，调用方保有材质的业务所有权。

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

## 2. 调用方对象与主要 API

### 2.1 `type`：在一个注册表上下文中描述类型

一个句柄含三个成员：`registry_` 共享持有注册表，`access_` 指向原生 `type_ops`，`record_` 指向已发布的注册记录。后二者至少一个有效即可查询类型。例如，未登记的 `std::vector<int>` 有原生序列能力；仅以描述登记的动态对象可以有字段记录而没有 C++ 类型 ID。

| 主要 API | 返回值及使用条件 |
| --- | --- |
| `resolve<T>(r) → type` | 从原生 T 取得操作表。注册表已冻结且有匹配记录时同时关联该记录；调用本身不登记 T。 |
| `resolve(r, type_id)`、`resolve(r, guid) → type` | 运行期身份查询。未冻结、身份无效或未找到时返回空句柄。 |
| `operator bool()`、`registered() → bool` | 前者判断有无类型描述，后者判断有无注册记录。已取得的句柄保存取得时的记录指针，需要新发布的描述时重新解析。 |
| `id() → type_id`、`guid() → guid` | 前者供运行期识别原生类型；后者优先使用登记的持久身份。缺省身份可为空，未登记的原生枚举返回空 GUID。 |
| `kind() → type_kind`、`is_enum() → bool`、`scalar_kind() → value_kind` | 区分结构类别与标量表示。枚举可以同时满足标量类别和枚举标志；空类型的类别为 invalid。 |
| `name() → string_view`、`schema_version() → uint32_t`、`registry() → const registry_ref&` | 读当前上下文中的登记信息。无记录时名称为空、版本为零。 |
| `capability<C>() → C::facade_type` | 查询类型级行为。缺失用空 Facade 表示；可以先询问序列的元素类型或对象的字段列表，再决定是否绑定实例。 |
| `extension<E>() → const E*`、`extension(type_id) → const void*` | 按扩展自身的类型键查找冻结元数据，缺失返回空指针。借用期间保留句柄或注册表。 |
| `operator== → bool` | 两个空句柄相等。有效句柄先比较注册表；有 C++ 类型 ID 时比较 ID，否则比较 GUID。 |

### 2.2 `instance` / `const_instance`：借用一个活对象

两者是 `basic_instance<Access>` 的可写与只读实例化。成员为 `type_` 和 `const void* data_`；返回地址的类型由 Access 决定。实例没有值缓冲或 setter 状态。对容器元素取到的实例遵循该容器的地址失效规则。

| 主要 API | 返回值及效果 |
| --- | --- |
| `view(r, T&) → instance`、`view(r, const T&) → const_instance` | 借用左值，省略 r 使用默认表。临时对象不能作为该入口的宿主。 |
| `from_object(type, address) → result<basic_instance>` | 从已知对象描述与匹配地址建立借用，适用于只有动态描述的对象。空地址返回 invalid_argument，空类型或非对象类型返回 not_found。地址的真实性由调用方保证。 |
| `valid()`、`type()`、`registry()`、`data()`、`as_const()` | 有效需要描述和地址同时存在。可写借用可降级为只读；宿主释放不会自动清空既有句柄。 |
| `try_cast<T>() → T* / const T*`、`object_data() → result<pointer>` | 精确匹配 C++ 类型 ID 后才返回 T 的地址。后者要求对象类别，返回擦除后的对象地址。 |
| `read_value() → result<gneiss::value>`、`assign(value) → error` | 在原生值和引擎通用值之间读写；需有相应转换。可写实例也接受受支持的标量输入。 |
| `assign(const_instance) → error`、`move_from(instance) → error` | 对已有对象执行原生赋值。复制要求类型 ID 匹配且支持复制赋值；当前移动入口要求匹配的对象类型和移动赋值操作。原实例句柄继续表示原地址。 |
| `capability<C>() → result<View>` | 用本实例绑定类型能力并保留访问权限。`as_sequence()`、`as_associative()`、`as_optional()`、`as_reference()`、`as_variant()` 是领域便捷入口。 |

### 2.3 `any`：在擦除原生类型后携带值和寿命

内部成员是 `type_`、`address_`、`mode_` 和按 `max_align_t` 对齐的 32 字节 `buffer_`。空模式没有值；inline_owned 在缓冲区构造，heap_owned 使用对齐分配；borrowed 与 const_borrowed 记录外部地址。选用内联要求大小与对齐均能容纳，且类型提供无异常重定位操作。移动内联值需要重新定位，移动堆值可移交地址，两种移动都会清空源。

| 主要 API | 返回值及所有权 |
| --- | --- |
| `any::make<T>(r, args...) → result<any>`、`generate<T>(r, factory) → result<any>` | 在最终存储处构造拥有值。工厂精确返回 T 时也能构造不可移动的对象。原生构造异常沿 C++ 调用链传播。 |
| `any::borrow(instance / const_instance) → any` | 包装外部地址，保留源的访问权限；调用者负责外部对象寿命。 |
| `any::materialize(const_instance) → result<any>`、`clone() → result<any>` | 从实际值创建独立拥有值，复制遵循 T 的语义；缺少所需复制能力时返回错误。any 自身只有移动构造和移动赋值。 |
| `valid()`、`type()`、`storage_kind()`、`owns_value()`、`is_mutable()`、`access()` | storage_kind 对外区分 empty、owned、borrowed、const_borrowed。拥有值可写，只读借用仍可供读取。 |
| `borrowable()`、`const_borrowable()`、`try_borrow()`、`try_borrow_const()` | 从左值借出实例。可写重载要求拥有值或可写借用；只读重载接受任何有效值。权限不足返回空实例。 |
| `try_cast<T>()`、`try_cast_const<T>()`、`reset()` | 精确类型访问保留 const 限定。临时 any 禁止借出指针或实例。`reset` 释放拥有值或解除借用；销毁 any 不会自动调用属性 setter。 |

### 2.4 `property`：冻结后可以在多个宿主间复用的字段描述

`property` 只有 `registry_` 和 `record_`。在对象 Facade 上调用 `find_property(name/id)` 或遍历 `properties()` 得到字段描述；随后才能把同一个字段绑定到某个具体宿主。继承字段仍指向最初声明它的类型，绑定时按已登记的基类转换调整宿主地址。

| 主要 API | 返回值及效果 |
| --- | --- |
| `operator bool()`、`id()`、`name()`、`type()`、`declaring_type()` | 分别检查有无记录，取得字段 ID、名称、字段值类型和声明者类型。后两者回答不同的问题，例如材质上的纹理槽字段由材质声明，字段值本身是容器。 |
| `capabilities()`、`readable()`、`writable()`、`borrowable<Access>()`、`const_borrowable()` | 区分能否取得/设置值和能否借到真实地址。按值 getter 可以可读，只写 setter 可以可写。 |
| `extension<E>()`、`extension(type_id)` | 返回字段自己的只读扩展元数据，与字段值类型上的扩展分开保存。 |
| `bind(instance) → result<value_ref>`、`bind(const_instance) → result<const_value_ref>` | 校验宿主上下文并定位字段。即使宿主可写，位置上的字段策略仍然生效。 |
| `get(const_instance)`、`copy(const_instance) → result<any>` | 前者可借用或物化，后者要求独立值；均使用传入的宿主。 |
| `set(instance, const_instance) → error`、`try_borrow(host)`、`try_borrow_const(host)` | 整体写入按位置规则提交。借用只在对应权限下能取实际地址时成功，失败返回空实例。 |

### 2.5 `value_ref` / `const_value_ref`：描述一次可重复定位的访问

两者共享 `type_`、`address_`、`binding_`、`sequence_` 和 `index_`。直接位置只需值类型和目标地址；属性位置将地址解释为宿主，把 `binding_` 指向字段操作表；序列位置保存容器地址、序列操作表和下标。每次访问序列位置都能重新定位元素，取出的元素借用则随地址失效。

| 主要 API | 返回值及提交时机 |
| --- | --- |
| `from_instance(host)`、`object_view.member(id/name)`、`sequence_view.element(i)` | 分别建立直接位置、字段位置、元素位置。后两者返回带错误的 result。 |
| `valid()`、`type()`、`registry()`、`as_const()` | 有效指位置带类型和地址；不保证该下标此刻仍在界内。 |
| `readable()`、`writable()`、`borrowable()`、`const_borrowable()` | 询问当前访问模式和操作表能提供哪些行为。代理元素可以同时可读、可写，而无法直接借用。 |
| `get() → result<any>`、`copy() → result<any>`、`read_value() → result<value>` | get 优先取得只读借用，必要时物化。copy 复用已物化的候选，或复制借用值。read_value 读取引擎通用值。 |
| `try_borrow() → basic_instance<Access>`、`try_borrow_const() → const_instance` | 只返回真实可用的地址。显式 setter 默认通过写入入口提交，可写借用需要相应策略。 |
| `set(const_instance)`、`set(value)`、受支持的 `set(T) → error` | 原生值路径检查类型、注册表与范围，按序列写函数、属性写函数、直接赋值的顺序选路。通用值先做相应转换。 |
| `modify(fn)`、`modify_copy(fn) → result<void>` | 回调接收可写实例。前者能直接借用时就地改，否则走候选。后者取得独立候选，回调成功才整体写回；setter 的错误返回调用方。 |

## 3. 注册表与内部记录

实现里，注册表状态名为 `type_registry_state`，字段记录名为 `detail::property_record`。记录保存描述和操作入口，实际字段值始终位于业务宿主或读取产生的候选中。

### 注册表持有哪些集合

| `type_registry_state` 成员 | 结构 | 用途 |
| --- | --- | --- |
| `types_` | `vector<unique_ptr<type_record>>` | 拥有非枚举记录。排序移动指针，记录本身地址稳定。 |
| `by_cpp_type_` | `map<type_id, type_record*>` | 用原生 C++ 类型 ID 索引相同记录，映射中的指针借自 types_。 |
| `enums_` | `map<type_id, type_record>` | 单独拥有枚举记录和显示项。按 ID 查 map，按 GUID 查枚举集合。 |
| `mutex_`、`is_frozen_` | 共享互斥锁、发布标志 | 登记、增补和冻结在写锁内进行；查询状态及解析入口使用读锁。该锁保护元数据，业务对象的并发读写由宿主管理。 |

`create_registry()` 建立共享所有者 `registry_ref`；省略上下文的入口使用 `default_registry()`。初始化分三步。

1. **登记。** `registration::type<T>(r)` 描述类型、基类和属性，`registration::enumeration<E>(r)` 描述名称和值。字段可登记成员、getter/setter 对、readonly getter 或 writeonly setter。`commit()` 校验后写入；其他模块可以用 `registration::extend_type<T>(r).capability<C>(data).commit()` 为已有类型增加能力。
2. **冻结。** `freeze(r)` 在临时集合里合并基类属性，检查继承链、名称/ID 冲突及关联类型。字段按 ID 排序，另建按名称排序的槽位索引。全部成功后替换属性数组，按 GUID、类型 ID 排列类型记录并置冻结标志。失败保留登记数据，可在可修复条件满足后重试。重复冻结成功，发布后增补返回 invalid_state。
3. **读取。** `registered_types(r) → result<type_range>` 在冻结前返回 not_ready，成功时遍历 types_，枚举另由 enums_ 管理。冻结后的非枚举 GUID 查询可二分查找。按运行期身份查询还可识别内置标量和已登记字段可达的部分原生类型；已知模板参数时直接走 `resolve<T>`。

### 类型记录与字段记录

| 记录 | 字段及类型 | 如何使用 |
| --- | --- | --- |
| type_record | `guid`、`type_id`、`schema_version:uint32`、`name:string_name` | 分别保存持久身份、原生身份、模式版本、注册名称。 |
| type_record | `properties:vector<property_record>`、`property_names:vector<size_t>` | 前者按字段 ID 排序；后者按名称排序，元素为前者的下标。两种查找最终得到同一个字段记录。 |
| type_record | `object:object_ops`、`native:const type_ops*`、`extensions:metadata` | 注册用对象操作、可选原生描述、当前 registry 的扩展。注册型能力的 Ops 和每次绑定的 data 一起放在扩展载荷里。 |
| type_record | `enumeration:bool`、`scalar:value_kind`、`entries:vector<enum_entry>` | 枚举记录保存底层值种类及名称/值条目；类型和枚举共用记录形状。 |
| property_record | `id:uint32`、`name:string_name`、`type_guid:guid` | 在宿主内定位字段，并描述字段值类型。 |
| property_record | `declaring_type:guid`、`declaring_id:type_id` | 标识最初声明者；继承合并后仍能定位正确的基类子对象。 |
| property_record | `access:property_access`、`accessor:property_ops`、`extensions:metadata` | 保存访问策略、具体访问操作及字段自己的扩展。字段值类型的原生表可从 accessor.access 取得。 |

`metadata` 保存一组类型键和共享的只读载荷。类型与字段各自拥有一组；查找按键顺序扫描。注册能力先暂存在 builder 内，合并时先检查重复键，再发布完整集合。例如批量增补两个能力，第二项与已有绑定冲突时，第一项也不会写入。

## 4. 原生操作表与字段访问表

`type_ops` 的粒度是原生类型 T。同一 T 的多个实例复用静态操作表。它描述 T 如何构造、复制、销毁和访问其结构；每个 registry 的字段名及配置由上一节的记录承载。

| type_ops 槽位 | 概略形状或参数方向 | 调用者与用途 |
| --- | --- | --- |
| 身份与布局 | `id`、`guid`、`size`、`alignment`、`empty`、`enumeration` | 类型查询、分配原生存储、识别空类型与枚举。 |
| 新建 | `default_construct(dst)`、`copy_construct(dst, src)` | dst 是未初始化存储。读取独立副本时使用复制构造。 |
| 销毁与搬移 | `destroy(obj)`、`relocate_nothrow(dst, src)` | 销毁活值；内联 any 移动时在目标位置重建值并结束源寿命。 |
| 更新已有值 | `copy_assign(dst, src)`、`move_assign(dst, src)` | dst 已含活对象。相应 C++ 操作不可用时槽可为空。 |
| 整体值转换 | `values:const value_ops*` | `read(address) → value`、`write(address, value) → error`。能整体转换的对象仍可保留其结构类别。 |
| 结构类别 | `category:variant` | 当前仅取一项：空槽、scalar_ops 指针，或 sequence、associative、optional、reference、variant 的 binding 指针。scalar_ops 记录标量的 value_kind。 |
| 扩展发现 | `representation`、`query_static_capability(type_id) → const void*` | 前者是独立的表示能力绑定，后者按 Contract 身份查询自定义静态绑定。 |

### object_ops 与 property_ops 的分工

`object_ops` 嵌入类型记录。`construct() → ref<void>` 创建独立拥有的对象；`as_object(address)` 取得多态对象接口；`base_type` 与 `upcast(address)` 配合，把派生对象地址调整到已登记的直接基类。普通值对象也可登记字段，多态对象另外通过 `dynamic_type(r)` 查询实际类型。

| property_ops 成员 | 含义 |
| --- | --- |
| `access:const type_ops*`、`state:void*` | 字段值的原生描述和访问器自带的上下文。登记时复制操作表；state 为借用，其提供者须使它覆盖访问期。 |
| `const_borrow(state, host)`、`borrow(state, host)` | 从宿主得到稳定的只读/可写字段地址。按值 getter 没有可长期借出的返回地址。 |
| `read_construct(state, host, dst) → error` | 直接在未初始化 dst 中构造读取结果。失败或抛异常时不得留下活对象。 |
| `write(state, host, src) → error` | src 是借用的输入值。setter 在这里校验并提交；实现该操作时须保证失败保持宿主原值。 |
| `allow_mutable_borrow:bool` | 显式标识允许可写借用。对于返回可写引用且配有 setter 的属性，这个决定影响编辑是否可以直接作用于成员。 |

### 能力专用 Ops

以 `sequence_ops` 为例，`element()` 返回元素的 type_ops，`size(host)` 读取长度。`const_at/at` 支持可寻址元素；`read_construct/write` 支持代理元素。另有 `fixed_size`、`max_size`、`resize`、`identity` 和 `replace` 描述容量限制、元素身份和替换。最小有效表要求能查询元素类型、长度，且能以只读地址或构造值的方式读取元素。

其余模型按各自结构提供不同操作：associative_ops 枚举键及按键查找/插入/删除；optional_ops 读取存在标志、当前值并按需 ensure/reset；variant_ops 保存候选类型入口，读取活动下标并 select 分支；reference_ops 区分目标地址、引用所有者和动态类型；representation_ops 通过 encode/decode 同步访问中间表示。这些函数指针保存在相应 `binding<C>.ops` 中，View 负责提供类型正确且权限匹配的宿主地址。

## 5. 能力如何组织和发现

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

领域能力仍由领域定义。例如 `asset::cap::reference` 提供资产目标类型和 GUID 读写，`serialization::cap::reference_snapshot` 提供引用快照语义。消费者应按需要的语义选择 Contract。

## 6. 读写链路

### 同一个字段 API 在不同存储上的结果

| 调用方持有的位置 | `get()` 读到了什么 | 如何修改原宿主 |
| --- | --- | --- |
| 可直接借用的普通数据成员 | 指向成员的只读借用 any | 用 `set` 整体赋值；允许可写借用时，`try_borrow()` 可以就地编辑。 |
| getter 按值返回对象，并有 setter | 拥有返回对象的 any | 改候选后对原位置 `set`；也可用 `write_path` 完成多层提交。 |
| getter 返回稳定的 const 引用，并有 setter | 只读借用 any，读取可以避免复制 | `set` 走 setter。若要局部编辑，`modify` 需要能够产生并提交独立候选。 |
| 只有按值 getter | 拥有读取结果的 any | 可以保留并修改读取结果。原字段缺少写入入口，修改候选不会改变宿主。 |
| 只有 setter | 没有可读值，无法从这里开始读改写 | 使用 `set` 提供完整兼容值。 |
| `vector<bool>` 的元素位置 | 拥有一个 bool 的 any | `element(i).set` 对应的操作通过容器和下标写回单个位。索取元素地址返回 unsupported，缩容后原位置可能返回 not_found。 |

例如，同样询问“第一个元素”，对 `vector<int>` 调用序列视图的 `at(0)` 可得到实际元素借用，重分配后该借用失效。调用 `element(0)` 得到的位置则在下次读写时重新查下标。两种 vector 都通过模板获得 sequence 能力，无需逐个登记。这里的下标只标识位置；插入或重排后，它可能指向不同的业务元素。

### 嵌套 getter/setter 的写回

假设宿主有属性 `a`，其 getter 按值返回子对象，子对象又有属性 `b`。以下调用各自承担不同责任。

1. `object_view.member("a")` 得到 `result<value_ref>`。对该位置 `get()` 得到拥有子对象的 any。借出子对象并修改 `b` 后，改动首先落在这个候选里；显式调用外层位置的 `set(candidate.try_borrow_const())` 才会触发宿主的 setter。
2. 若已持有字段 ID 路径，直接用 `write_path(root, path, input)`。它对可写借用就地递归；遇到计算属性则持有候选，先写最内层，再逐层调用 setter。某一层只读或拒绝值时，错误沿调用链返回。独立候选的复制遵循原生 C++ 语义，共享引用目标和用户 setter 的外部副作用没有深拷贝回滚保证。
3. 只读展示用 `read_path(root, path)`，它在递归期间保活中间 getter 的值。需要长期定位的调用方保存宿主身份与路径。`resolve_path` 返回位置，要求每个中间节点可借用；按值返回的中间层应走 `read_path/write_path`。

单层编辑也可用 `location.modify(fn)`：若有可写借用就地执行，否则走候选写回。`modify_copy(fn)` 始终先准备独立候选，回调成功才调用 `set`。因此直接借用上已经发生的写入，在回调报错时仍可能可见。View 基类只绑定活实例，计算属性的提交规则集中在位置和路径层。

路径步骤支持 `property_id`、字符串映射键、序列下标及元素 GUID。启用 `persistent=true` 时，可变长序列拒绝位置下标；需要跨重排寻址应由模型提供稳定元素身份。字段显示名称可以用于即时 `member(name)`，结构路径使用字段 ID。

## 7. 文件结构与包含边界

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

最后三行的分层适用于 `sequence`、`associative`、`optional`、`reference`、`variant` 和 `representation`。持有擦除句柄的代码只包含 `type.hpp` 或 `instance.hpp` 及实际调用的能力头；添加原生容器适配时包含相应模型头。`view.hpp` 和 `resolve.hpp` 需要装配原生 T，因而通过 `type_ops.hpp` 引入模型。这样可以在一个目录内维护某项能力，同时控制包含方向。
