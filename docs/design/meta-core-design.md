<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Meta 核心对象与实现设计

本文描述 Gneiss 引擎内部 C++20 反射系统的实现，以 `1bf61bd7` 为基线；类型查询和注册表已更新至 PLAN-133 阶段 D。先按对象说明可调用的 API，再展开注册表、记录和操作表的组成，最后以嵌套属性编辑说明它们怎样协作。下列伪 C++ 声明按职责排列成员，省略部分命名空间、模板约束与修饰符。注释标明所有权与写入条件。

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

```cpp
class type {
    registry_ref registry_;               // 共享持有查询上下文
    const type_ops* access_;              // 原生类型表，可为空
    const detail::type_record* record_;   // 当前表中发布的记录，可为空
public:
    explicit operator bool() const;       // access_ 或 record_ 有效
    bool registered() const;              // 仅检查 record_
    const registry_ref& registry() const;

    type_id id() const;                   // 运行期原生身份
    gneiss::guid guid() const;            // 持久身份，允许为空
    string_view name() const;             // 无注册名称时为空
    uint32_t schema_version() const;      // 无记录时为零
    type_kind kind() const;
    bool is_enum() const;
    value_kind scalar_kind() const;

    template<class C> auto capability() const -> typename C::facade_type;
    template<class E> const E* extension() const;
    const void* extension(type_id key) const;
    friend bool operator==(const type&, const type&);
};

// 模板入口总能利用 T 的原生表；运行期身份查询面向冻结后的注册表。
template<class T> type resolve(const registry_ref& r);
type resolve(const registry_ref& r, type_id id);
type resolve(const registry_ref& r, guid id);
type resolve(const registry_ref& r, const type& source);
```

`resolve(r, source)` 将原生描述关联到目标注册表，传入空表可移除上下文。纯动态描述只在原表内有效。`view(r, instance)` 使用相同规则，保留实例地址和编译期读写权限；临时实例句柄可以传入，临时业务对象不能借用。

两个有效句柄先比较注册表，再按 C++ 类型 ID 比较；双方都没有 ID 时才按 GUID 比较。未登记的原生枚举 GUID 可为空。缺少能力会得到空 Facade，缺少扩展会得到空指针。

### 2.2 `instance` / `const_instance`：借用一个活对象

两者是 `basic_instance<Access>` 的可写与只读实例化。成员为 `type_` 和 `const void* data_`；返回地址的类型由 Access 决定。实例没有值缓冲或 setter 状态。对容器元素取到的实例遵循该容器的地址失效规则。

```cpp
template<access_mode A>
class basic_instance {
    meta::type type_;
    const void* data_;                    // 借用，寿命由宿主决定
    using pointer = access_pointer_t<void, A>;
public:
    static result<basic_instance> from_object(meta::type, pointer);
    bool valid() const;
    explicit operator bool() const;
    meta::type type() const;
    const registry_ref& registry() const;
    pointer data() const;
    template<class T> access_pointer_t<T, A> try_cast() const;
    result<pointer> object_data() const;  // 要求对象类别
    const_instance as_const() const;

    result<value> read_value() const;
    template<class C> auto capability() const;  // result<带 A 权限的 View>
    // 便捷入口：as_sequence / as_associative / as_optional / as_reference / as_variant

    // 以下写入方法仅对 read_write 开放；const 限定的是借用句柄。
    error assign(const value&) const;
    template<class T> error assign(const T& scalar) const;
    error assign(const const_instance& source) const;
    error move_from(const instance& source) const;
};

using instance       = basic_instance<access_mode::read_write>;
using const_instance = basic_instance<access_mode::read_only>;
template<class T> instance view(const registry_ref& r, T& object);       // 可写左值
template<class T> const_instance view(const registry_ref& r, const T& object); // 只读左值
```

`try_cast<T>()` 精确匹配类型 ID。`from_object` 要求调用者保证地址对应所给描述，空地址返回 invalid_argument，非对象类型返回 not_found。原生复制赋值要求类型匹配且提供复制操作；`move_from` 还要求对象类别及移动赋值入口。两者都作用于已有对象。

### 2.3 `any`：在擦除原生类型后携带值和寿命

内部成员是 `type_`、`address_`、`mode_` 和按 `max_align_t` 对齐的 32 字节 `buffer_`。空模式没有值；inline_owned 在缓冲区构造，heap_owned 使用对齐分配；borrowed 与 const_borrowed 记录外部地址。选用内联要求大小与对齐均能容纳，且类型提供无异常重定位操作。移动内联值需要重新定位，移动堆值可移交地址，两种移动都会清空源。

```cpp
class any {
    enum class mode { empty, inline_owned, heap_owned, borrowed, const_borrowed };
    alignas(std::max_align_t) std::byte buffer_[32];
    meta::type type_;
    const void* address_;
    mode mode_;
public:
    any();
    any(const any&) = delete;
    any& operator=(const any&) = delete;
    any(any&&) noexcept;
    any& operator=(any&&) noexcept;
    ~any();

    template<class T, class... Args>
    static result<any> make(const registry_ref&, Args&&...);
    template<class T, class F>
    static result<any> generate(const registry_ref&, F&& factory); // 工厂精确返回 T
    static any borrow(const instance&);
    static any borrow(const const_instance&);
    static result<any> materialize(const const_instance&);
    result<any> clone() const;            // 按 T 的复制语义取得独立拥有值

    meta::type type() const;
    bool valid() const;
    bool owns_value() const;
    bool is_mutable() const;
    access_mode access() const;
    any_storage_kind storage_kind() const; // 两种拥有模式对外均为 owned

    bool borrowable();                    // 能否借出可写实例
    bool borrowable() const;              // 能否借出只读实例
    bool const_borrowable() const;
    instance try_borrow() &;
    const_instance try_borrow() const &;
    const_instance try_borrow_const() const &;
    template<class T> T* try_cast() &;
    template<class T> const T* try_cast() const &;
    template<class T> const T* try_cast_const() const &;
    void reset();
};
```

借出地址需要保活 any 及其宿主；右值禁止借出实例或指针。`reset()` 和析构只处理当前存储的寿命。由 getter 得到的拥有值即使发生修改，也需要通过原位置提交。原生构造或复制异常可向调用方传播。

### 2.4 `property`：冻结后可以在多个宿主间复用的字段描述

`property` 只有 `registry_` 和 `record_`。在对象 Facade 上调用 `find_property(name/id)` 或遍历 `properties()` 得到字段描述；随后才能把同一个字段绑定到某个具体宿主。继承字段仍指向最初声明它的类型，绑定时按已登记的基类转换调整宿主地址。

```cpp
class property {
    registry_ref registry_;
    const detail::property_record* record_;
public:
    explicit operator bool() const;
    property_id id() const;
    string_view name() const;
    meta::type type() const;              // 字段值的类型
    meta::type declaring_type() const;    // 最初声明该字段的宿主类型
    template<class E> const E* extension() const;
    const void* extension(type_id key) const;

    property_capabilities capabilities() const;
    bool readable() const;
    bool writable() const;
    template<access_mode A> bool borrowable() const;
    bool const_borrowable() const;

    result<value_ref> bind(const instance& host) const;
    result<const_value_ref> bind(const const_instance& host) const;
    result<any> get(const const_instance& host) const;   // 可借用，也可物化
    result<any> copy(const const_instance& host) const;  // 独立拥有值
    error set(const instance& host, const const_instance& input) const;
    template<access_mode A>
    basic_instance<A> try_borrow(const basic_instance<A>& host) const;
    const_instance try_borrow_const(const const_instance& host) const;
};
```

`bind` 校验宿主所属注册表并保留字段权限。判断能否编辑应看 `writable()`；判断能否就地改还要看可写借用。按值 getter 和只写 setter 都说明这两个问题需要分别回答。

### 2.5 `value_ref` / `const_value_ref`：描述一次可重复定位的访问

两者共享 `type_`、`address_`、`binding_`、`sequence_` 和 `index_`。直接位置只需值类型和目标地址；属性位置将地址解释为宿主，把 `binding_` 指向字段操作表；序列位置保存容器地址、序列操作表和下标。每次访问序列位置都能重新定位元素，取出的元素借用则随地址失效。

```cpp
template<access_mode A>
class basic_value_ref {
    meta::type type_;
    const void* address_;                 // 目标、字段宿主或序列容器
    const property_ops* binding_;         // 属性位置使用
    const cap::sequence_ops* sequence_;   // 序列位置使用
    size_t index_;                        // 访问时重新检查范围
public:
    static basic_value_ref from_instance(basic_instance<A> target);
    bool valid() const;
    explicit operator bool() const;
    meta::type type() const;
    const registry_ref& registry() const;
    const_value_ref as_const() const;

    bool readable() const;
    bool writable() const;
    bool borrowable() const;
    bool const_borrowable() const;
    result<any> get() const;              // 优先只读借用，否则物化
    result<any> copy() const;             // 已拥有则复用，否则复制
    result<value> read_value() const;
    basic_instance<A> try_borrow() const;
    const_instance try_borrow_const() const;

    // 仅 read_write 开放。序列代理或属性 setter 可接管写入。
    error set(const const_instance& input) const;
    error set(const value& input) const;
    template<class T> error set(const T& scalar) const;
    template<class F> result<void> modify(F&& edit) const;
    template<class F> result<void> modify_copy(F&& edit) const;
};

using value_ref       = basic_value_ref<access_mode::read_write>;
using const_value_ref = basic_value_ref<access_mode::read_only>;
```

`valid()` 只检查已持有类型和宿主地址。容器缩容后访问原元素可返回 not_found。`set(const_instance&)` 检查类型、上下文和范围；直接借用不可用时，写入仍可通过代理或 setter 成功。

### 2.6 `gneiss::value`：编辑器、路径和快照使用的通用值

`value` 是可复制的聚合值。`value{0.5f}` 保存 float，`value{std::string{"灯光"}}` 拥有字符串。反射读写用 `kind()` 区分业务类别，用 `std::get_if<T>(&v.payload)` 安全取载荷。默认构造产生 invalid。若需要携带任意原生 C++ 对象并保留其构造、移动和析构语义，使用 `meta::any`。

```cpp
struct value {
    using storage_type = std::variant<
        std::monostate, bool, int64_t, uint64_t, float, double, std::string, guid,
        math::vector2, math::vector3, math::vector4, math::quaternion,
        math::matrix3, math::matrix4, ref<meta::object>,
        record_value, sequence_value, map_value, optional_value, variant_value,
        asset_reference_value, object_reference_value>;
    static constexpr auto kind_index = /* 每个存储分支对应的 value_kind */;
    storage_type payload;
    value_kind kind() const noexcept;
    bool operator==(const value&) const;
};

bool is_scalar_value_kind(value_kind kind);
error validate_persistent_value(const value& root, size_t maximum_depth = 64);
```

`value_kind` 有独立编号。文件或协议需要类别时应使用约定的标签，不能把 `payload.index()` 当作持久编号。运行时对象分支保存强引用，复制后共享目标，比较时按对象身份。持久化校验会拒绝这种活对象引用，并检查数据树中的重复字段、重复键和深度。资产引用值持有类型 GUID 和 URI；新资产模块中的纹理槽也可以通过自身的能力读写 GUID。

```cpp
struct value_property  { uint32_t id; value content; };
struct value_map_entry { value key; value content; };
struct record_value_data   { guid type; vector<value_property> properties; };
struct sequence_value_data { vector<value> elements; vector<guid> identities; bool fixed, keyed; };
struct map_value_data      { vector<value_map_entry> entries; };
struct optional_value_data { optional<value> content; };
struct variant_value_data  { string alternative; value content; };
struct asset_reference_value  { guid type; string uri; };
struct object_reference_value { guid document; guid object; };
```

五种结构化包装（如 `record_value`）从相应的 data 构造，复制输入并共享只读内容，`get() const` 返回 data 的常量引用。要修改一棵已发布的值树，构造替换节点。记录按字段 ID、映射按键比较内容，序列保留元素顺序。读取结构化快照与读取单个字段是两个操作：`property.get(host)` 交付原生 any，`location.read_value()` 只在支持整体值读取时交付 value。

### 2.7 `access_mode`：从宿主到成员的权限传递

```cpp
enum class access_mode : uint8_t { read_only, read_write };
template<access_mode A> constexpr bool is_mutable_v = A == access_mode::read_write;
template<access_mode A> constexpr bool is_const_v = A == access_mode::read_only;
template<access_mode A> concept mutable_access = is_mutable_v<A>;
template<class T, access_mode A> using access_type_t = conditional_t<is_mutable_v<A>, T, const T>;
template<class T, access_mode A> using access_pointer_t = access_type_t<T,A>*;
template<class T, access_mode A> using access_reference_t = access_type_t<T,A>&;
template<class T> constexpr access_mode access_mode_of_v = /* 按去引用后的 T 是否 const 决定 */;
```

例如，对 `const lamp&` 调用 `view` 得到 const_instance，绑定对象能力后，`member` 只能产生 const_value_ref。对可写 lamp 调用同一条链得到 value_ref，但只读字段仍由其操作表拒绝写入。前一层由模板限定可调用的方法，后一层由字段或元素的实际写入策略决定。需要把可写对象交给只读访问者时，显式使用 `as_const()`；`const instance&` 只限制句柄自身，仍可写其目标。

### 2.8 多态对象协议与对象字段能力

普通结构体可直接注册字段。若调用者只有基类引用，还需要从该引用找回最派生对象的类型与地址。当前 Meta 采用抽象基类 `object` 和 CRTP 辅助类 `object_type<T, Base>`；仓库中没有单独的 `object_base.hpp`。

```cpp
class object {
public:
    virtual ~object() = default;
    meta::type dynamic_type() const;
    meta::type dynamic_type(const registry_ref&) const;
    virtual const void* dynamic_address() const noexcept = 0;
protected:
    virtual const type_ops* dynamic_ops() const noexcept = 0;
};

template<class T, class Base = object>
class object_type : public Base {
public:
    const void* dynamic_address() const noexcept override; // 完整 T 对象的地址
protected:
    const type_ops* dynamic_ops() const noexcept override; // T 的原生操作表
};
```

每个需要报告自身实际类型的派生层都应传入自己的 T，例如 `light : object_type<light>` 和 `spot : object_type<spot, light>`。从 `const object& o` 出发，可以用 `const_instance::from_object(o.dynamic_type(r), o.dynamic_address())` 构造只读借用。希望反射遍历继承字段时，还需登记基类以及派生类型的 `.base<light>()`。实例所有权由业务对象或 ref 的持有人负责。

`meta::cap::object` 则是字段和构造信息的查询协议，普通结构体同样适用。Facade 提供 `properties()`、`find_property(id/name)`、`base_type()`、`is_a(type)`、`can_construct()` 和 `construct() → result<ref<void>>`；绑定实例后的 View 提供 `properties()`、`member(id/name)` 和 `cast(type)`。从派生对象访问已登记的基类子对象时使用 View 的 cast，它会调整地址；`instance.try_cast<T>()` 只做精确原生类型匹配。

## 3. 注册表与内部记录

实现里，注册表状态名为 `type_registry_state`，字段记录名为 `detail::property_record`。记录保存描述和操作入口，实际字段值始终位于业务宿主或读取产生的候选中。

### 注册表持有哪些集合

```cpp
using registry_ref = std::shared_ptr<type_registry_state>;

class type_registry_state {
    mutable std::shared_mutex mutex_;                 // 仅保护元数据
    std::vector<std::unique_ptr<type_record>> types_; // 拥有对象及枚举的正式记录
    type_indexes indexes_;                           // by_id 和 by_guid 各自保存 type_entry
    std::atomic<bool> is_frozen_{false};
};
```

每个 type_entry 保存原生操作表指针和正式记录指针。仅登记原生能力时只有前者，仅由 GUID 描述的动态类型可以只有后者。所有者数组扩容时记录地址保持稳定。登记、增补、冻结持写锁，按身份查类型仍持读锁。冻结成功后以 release 发布状态；遍历入口以 acquire 读取状态，然后借用只读记录数组。业务对象的并发访问由其宿主协调。

新宿主通过 `registry_builder` 构建并发布表。旧宿主仍可用 `create_registry()` 建表，省略上下文的旧入口使用 `default_registry()`。

1. **登记。** `registration::type<T>(r)` 描述类型、基类和属性，`registration::enumeration<E>(r)` 描述名称和值。字段可登记成员、getter/setter 对、readonly getter 或 writeonly setter。`commit()` 校验后写入；其他模块可以用 `registration::extend_type<T>(r).capability<C>(data).commit()` 为已有类型增加能力。新宿主也可用 `registration::native_type<T>(builder)` 显式加入原生类型，后续可升级为正式记录。
2. **冻结。** 宿主调用 `builder.freeze()`。准备阶段在临时表中按基类优先建立有效字段索引，并将直接声明的字段类型加入候选身份索引；缺少依赖、继承环、字段 ID 或名称冲突都会返回错误。分配及用户类型回调也在准备阶段执行。发布阶段交换已完成的索引并设置冻结标志。失败后可以补登记并重试；成功后宿主持有共享读句柄。旧入口 `freeze(r)` 仍支持重复调用。
3. **读取。** `registered_types(r) → type_range` 在空句柄或冻结前返回空范围，发布后遍历所有正式记录（含枚举），顺序未指定。类型与字段的范围、迭代器、取出的元素句柄各自保活注册表。仅原生登记的类型可通过 ID 或自身非空 GUID 查询。空表的身份索引为空；序列化模块显式添加内置标量。按身份查询只读对应索引，模板查询 `resolve<T>(r)` 本身就可取得原生能力。

### 类型记录与字段记录

```cpp
struct property_record {
    uint32_t id;
    guid type_guid;                       // 字段值类型的持久身份
    property_access access;
    string_name name;
    property_ops accessor;                // 按值保存字段访问表
    guid declaring_type;                  // 声明者的持久身份
    type_id declaring_id;                 // 声明者的原生身份
    metadata extensions;
};

struct property_index {
    vector<const property_record*> properties;    // 按字段 ID 排列的声明地址
    vector<size_t> names;                         // 按字段名排列的 properties 下标
};

struct type_record {
    gneiss::guid guid;
    gneiss::type_id type_id;
    uint32_t schema_version;
    string_name name;

    vector<property_record> declared_properties;  // 拥有本层声明，登记后地址稳定
    property_index index;                         // 有效字段，含继承成员
    object_ops object;
    metadata extensions;                  // 含本注册表的能力绑定及配置

    bool enumeration;
    value_kind scalar;
    vector<enum_entry> entries;           // 枚举显示名称和值
    const type_ops* native;               // 动态描述允许为空
};
```

基类和派生类的字段索引可以指向同一条声明。按 ID 查找直接定位记录指针，按名称查找先定位下标。字段范围和迭代器都保活注册表。绑定派生实例时，访问器沿登记的继承链调整宿主地址，再读写声明者的基类子对象。

`metadata` 保存一组类型键和共享的只读载荷。类型与字段各自拥有一组；查找按键顺序扫描。注册能力先暂存在 builder 内，合并时先检查重复键，再发布完整集合。例如批量增补两个能力，第二项与已有绑定冲突时，第一项也不会写入。

## 4. 原生操作表与字段访问表

`type_ops` 的粒度是原生类型 T。同一 T 的多个实例复用静态操作表。它描述 T 如何构造、复制、销毁和访问其结构；每个 registry 的字段名及配置由上一节的记录承载。

```cpp
struct scalar_ops {
    value_kind kind;
};

struct value_ops {
    value (*read)(const void* obj);
    error (*write)(void* obj, const value& input);
};

struct type_ops {
    bool enumeration, empty;
    type_id id;
    gneiss::guid guid;
    size_t size, alignment;

    void (*default_construct)(void* dst);             // dst 尚未构造
    void (*copy_construct)(void* dst, const void* src);
    void (*destroy)(void* obj) noexcept;
    void (*relocate_nothrow)(void* dst, void* src) noexcept; // 结束源寿命
    void (*copy_assign)(void* dst, const void* src);  // dst 已有活对象
    void (*move_assign)(void* dst, void* src);

    const value_ops* values;
    const cap::binding<cap::representation>* representation;
    const void* (*query_static_capability)(type_id contract) noexcept;
    using category_ops = std::variant<
        std::monostate, const scalar_ops*,
        const cap::binding<cap::sequence>*, const cap::binding<cap::associative>*,
        const cap::binding<cap::optional>*, const cap::binding<cap::reference>*,
        const cap::binding<cap::variant>*>;
    category_ops category;
};
```

不支持的原生操作对应空槽。结构类别互斥，整体值转换与表示能力各占独立槽，因此结构化对象也可以提供整体转换。

### object_ops 与 property_ops 的分工

`object_ops` 嵌入类型记录。`construct() → ref<void>` 创建独立拥有的对象；`as_object(address)` 取得多态对象接口；`base_type` 与 `upcast(address)` 配合，把派生对象地址调整到已登记的直接基类。普通值对象也可登记字段，多态对象另外通过 `dynamic_type(r)` 查询实际类型。

```cpp
struct object_ops {
    type_id base_type;
    void* (*upcast)(void* derived);
    ref<void> (*construct)();
    object* (*as_object)(void* address);
};

struct property_ops {
    const type_ops* access;               // 字段值的原生类型
    const void* (*const_borrow)(const void* host);
    void* (*borrow)(void* host);
    error (*read_construct)(const void* host, void* dst);
    error (*write)(void* host, const void* src);
    bool allow_mutable_borrow;
};
```

`read_construct` 成功时须在未初始化的目标内构造一个值，失败或抛异常时须保持目标未构造。`write` 在调用期间借用输入，失败时须保留宿主原值。显式允许可写借用的属性可以绕过 setter 就地编辑。

### 能力专用 Ops

以序列为例，一份绑定同时携带操作表与该 Contract 的配置。元素可能有稳定地址，也可能像 `vector<bool>` 那样必须经代理读写。

```cpp
template<class C>
struct binding {
    typename C::ops_type ops;
    typename binding_detail::binding_data<C>::type data; // C 未声明 data_type 时为空配置
};

struct sequence_ops {
    const type_ops& (*element)();
    size_t (*size)(const void* host);

    const void* (*const_at)(const void* host, size_t index);
    void* (*at)(void* host, size_t index);
    void (*read_construct)(const void* host, size_t index, void* dst);
    error (*write)(void* host, size_t index, const void* src);

    bool fixed_size;
    size_t (*max_size)(const void* host);
    void (*resize)(void* host, size_t count);
    guid (*identity)(const void* host, size_t index);
    error (*replace)(void* host, const function<error(void*, const type_ops&)>& fill);

    bool valid() const { return element && size && (const_at || read_construct); }
};
```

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

## 7. 常规用法：注册并编辑一盏灯

以下四段 C++ 共用同一组类型与注册表。灯的开关是普通成员；参数由 getter 按值返回，setter 负责拒绝负亮度。这个区别决定了单字段赋值和嵌套写入分别走哪条路径。

### 定义数据与字段身份

```cpp
namespace e = gneiss;
namespace m = gneiss::meta;

struct light_settings {
    static constexpr auto type_guid = e::guid::literal("e43f21f0-fe81-4524-a58d-9130dac19083");
    float intensity = 1.0f;
};

class lamp {
    light_settings settings_;
public:
    static constexpr auto type_guid = e::guid::literal("ca145d30-eede-4baf-92cc-10d3986bba82");
    bool enabled = true;
    light_settings settings() const { return settings_; }
    e::error set_settings(const light_settings& next) {
        if (next.intensity < 0) return e::error::invalid_argument;
        settings_ = next;
        return e::error::success;
    }
};

constexpr e::property_id enabled_id{1}, settings_id{2}, intensity_id{1};
```

字段 ID 的作用域是声明类型。lamp 的 enabled 和 light_settings 的 intensity 可以同为 1。将字段 ID 用于路径时，每一步由当前对象解析。

### 登记类型，再由独立模块增补能力

假设编辑器以能力发现方式询问“该类型的数值使用什么单位”。以下 Contract 只有类型级查询；配置按注册表绑定。若只是读取一段被动描述数据，也可以直接登记 metadata。

```cpp
struct unit_facade;
struct display_unit {
    struct ops_type {
        std::string_view (*name)(bool);
        constexpr bool valid() const noexcept { return name != nullptr; }
    };
    using facade_type = unit_facade;
    using data_type = bool; // true 使用缩写
};
struct unit_facade : m::cap::type_capability_base<display_unit> {
    using type_capability_base::type_capability_base;
    std::string_view name() const {
        return ops()->name(selected_binding()->data); // 调用前先判定 Facade 有效
    }
};

e::error register_lamp(const m::registry_ref& r) {
    auto status = m::registration::type<light_settings>(r).name("light_settings")
        .property<&light_settings::intensity>(intensity_id, "intensity").commit();
    if (status.failed()) return status;
    status = m::registration::type<lamp>(r).name("lamp")
        .property<&lamp::enabled>(enabled_id, "enabled")
        .property<&lamp::settings, &lamp::set_settings>(settings_id, "settings").commit();
    if (status.failed()) return status;

    display_unit::ops_type ops{[](bool abbreviated) -> std::string_view {
        return abbreviated ? "lm" : "lumen";
    }};
    status = m::registration::extend_type<light_settings>(r)
        .capability<display_unit>(ops, true).commit();
    if (status.failed()) return status;
    return m::freeze(r);
}
```

扩展模块只提交自己的能力，无需重新声明宿主字段。查询时可用 `resolve<light_settings>(r).capability<display_unit>()`；有效 Facade 的 `name()` 在本表中返回 lm。原生模板已提供的能力（例如 vector 的 sequence）可直接查询。

### 遍历字段，从只读宿主读取当前值

```cpp
template<class Visit>
e::error visit_lamp(const m::registry_ref& r, const lamp& light, Visit visit) {
    auto host = m::view(r, light);
    auto object = host.capability<m::cap::object>();
    if (!object) return object.error();
    for (auto field : object->properties()) {
        if (!field.readable()) continue;
        auto current = field.get(host);
        if (!current) return current.error();
        visit(field, current->try_borrow_const());
    }
    return e::error::success;
}
```

访问者可用 `field.id()`、`field.name()`、`field.type()` 生成 Inspector 行。enabled 的读取可借用宿主，settings 的读取则拥有 getter 返回的临时值；访问者同步使用借用，循环体中的 any 使后者在回调期间保持有效。只需要字段清单时，直接遍历类型 Facade 的 `properties()` 即可。

### 设置单个属性，并通过路径写回按值 getter

```cpp
e::error edit_lamp(const m::registry_ref& r, lamp& light, float intensity) {
    auto host = m::view(r, light);
    auto object = host.capability<m::cap::object>();
    if (!object) return object.error();
    auto enabled = object->member(enabled_id);
    if (!enabled) return enabled.error();
    auto status = enabled->set(e::value{false});
    if (status.failed()) return status;

    e::property_path path{settings_id, intensity_id};
    status = m::write_path(host, path, e::value{intensity});
    if (status.failed()) return status;
    auto readback = m::read_path(host.as_const(), path);
    if (!readback) return readback.error();
    const auto* number = std::get_if<float>(&readback->payload);
    return number && *number == intensity ? e::error::success : e::error::invalid_state;
}
```

调用顺序是创建 `auto r = m::create_registry()`、检查 `register_lamp(r)`、构造 `lamp light`，然后遍历或编辑。`edit_lamp(r, light, 2.5f)` 成功后，灯关闭，亮度为 2.5。随后传入负亮度时，最外层 setter 返回 invalid_argument，先前亮度仍为 2.5。开关与亮度是两次独立写入，即使第二次失败，第一次成功的修改仍生效。

`property_path` 由 `property_step` 组成，步骤可为字段 ID、序列下标、映射字符串键或元素 GUID。只对最终位置做操作，且中间层均可借用时，用 `resolve_path`；遇到示例中的按值 getter，用 `read_path/write_path` 管理候选的寿命与提交。持久路径若跨越可变长序列，应使用该模型支持的元素 GUID。

## 8. 文件结构与包含边界

以下路径相对于 `engine/include/gneiss/engine/core/`。通用数据类型位于 data 层，原生对象的注册、借用和路径解释位于 meta 层。

```text
data/
  value.hpp                                 通用值、结构化节点与持久化校验
  property_id.hpp, property_path.hpp         字段身份、路径步骤和路径文本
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
