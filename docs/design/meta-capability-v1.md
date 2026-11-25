# Gneiss Meta — Open Capability System V1

> 状态：设计草案 · C++20 · 面向实现 · access_mode 修订

## 1. 目标与边界

Capability Contract 是独立的能力身份，不是 Facade，也不是 Ops。Meta 核心提供开放查询与绑定协议，不依赖 Asset、Scene、Editor 等模块。原生类型不需要注册即可查询静态能力；注册级能力在 registry 冻结前绑定，冻结后只读。

V1 不引入全局可变 capability registry、运行时 provider、自动模板实例化或热卸载。C++20 无法枚举任意模板特化；静态发现必须有候选集合，外部模块独立扩展则通过 registry 完成。

## 2. 职责与公共 API

| 组件 | 职责 |
|---|---|
| Contract `C` | 唯一能力身份及关联类型 |
| `C::ops_type` | 不可变类型擦除操作表 |
| `C::facade_type` | 类型级接口 |
| `C::view_type<Access>` | 可选实例级接口 |
| `C::traits_type<T>` | 可选默认强类型适配 |
| `capability_model<C, Traits>` | 生成静态 Ops |
| `capability_binding<C, Traits>` | 显式选择适配实现 |
| `static_capability_traits<T>` | 类型所有者声明额外原生能力 |
| `capability_access` | 查询与底层访问 SPI |

```cpp
// 查询
 type.capability<C>();
 instance.capability<C>();
 facade.bind(instance);
// 注册（冻结前）
 builder.extend_type<T>().capability<C>();
 builder.extend_type<T>().capability<C, CustomTraits>();
 builder.extend_type<T>().capability<C>(ops);
```

```mermaid
flowchart TD
  T[meta::type] --> F[Facade]
  I[basic_instance] --> F
  F -->|bind| V[View]
  F --> A[capability_access]
  V --> A
  A --> N[Native type_ops]
  A --> R[Frozen type_record]
  N --> O[Ops]
  R --> O
  M[Model] --> O
  B[Binding] --> M
  D[Builtin / Static List / Registry] --> B
```

## 3. 核心协议

访问权限统一使用 `gneiss::meta::access_mode`，公共定义位于 `meta/access_mode.hpp`，完整实现见配套文档 `gneiss-meta-value-access-v1.md` §2.2。Contract 的 `view_type` 必须接受 `access_mode` 非类型模板参数；不再接受 bool。`read_write` 仅表示权限上限，具体操作仍由 Ops 决定。纯类型级 Contract 无须提供 View。

以下通用代码位于 `gneiss::meta::cap`，除非另有说明。各片段按依赖顺序组织；标准库头文件及已有引擎声明省略。

```cpp
template<class C, class Traits> struct capability_model;

template<class C, class Traits>
struct capability_binding {
  using capability_type = C;
  using traits_type = Traits;
};

template<class... Entries> struct capability_list {};

template<class T> struct static_capability_traits {
  using type = capability_list<>;
};

template<class C>
concept capability_contract = requires {
  typename C::ops_type;
  typename C::facade_type;
};

template<class Ops>
concept capability_ops = requires(const Ops& ops) {
  { ops.valid() } noexcept -> std::same_as<bool>;
};

template<class C, class T>
using default_traits_t = typename C::template traits_type<T>;

template<class C, access_mode Access, class = void>
struct view_of { using type = void; };

template<class C, access_mode Access>
struct view_of<C, Access,
    std::void_t<typename C::template view_type<Access>>> {
  using type = typename C::template view_type<Access>;
};

template<class C, access_mode Access>
using view_of_t = typename view_of<C, Access>::type;

template<class C>
gneiss::type_id capability_id() noexcept {
  return runtime_type_of<C>();
}
```

Contract 在 Facade/View 定义前完整声明；其中关联类型可以前置声明。不要在 Contract concept 中要求 Facade 完整或可构造，否则会在基类实例化时形成循环依赖。完整接口检查应在实际查询或注册时进行。

每个 Contract 对应唯一 Ops 布局。同一 Ops 类型可被多个 Contract 共享，但绑定互相独立。`type_id` 必须在支持的模块间一致；不作为持久化 schema ID。V1 假设所有模块使用同一 SDK/ABI 重新编译。

## 4. 查询与存储

`type_ops` 新增一个统一查询入口，替代各具体能力字段：

```cpp
// namespace gneiss::meta
struct type_ops {
  // existing operations ...
  const void* (*query_capability)(gneiss::type_id) noexcept{};
};
```

注册级扩展使用 Contract 而非 Ops 作为键：

```cpp
template<class C>
struct capability_extension {
  typename C::ops_type ops;
};

struct capability_access {
  template<class C>
  static const typename C::ops_type* get_native_ops(
      const meta::type& t) noexcept {
    if (!t.access_ || !t.access_->query_capability) return nullptr;
    return static_cast<const typename C::ops_type*>(
        t.access_->query_capability(capability_id<C>()));
  }

  template<class C>
  static const typename C::ops_type* get_registered_ops(
      const meta::type& t) noexcept {
    auto* ext = t.template extension<capability_extension<C>>();
    return ext ? std::addressof(ext->ops) : nullptr;
  }

  template<class C>
  static const typename C::ops_type* get_ops(
      const meta::type& t) noexcept {
    if (!t) return nullptr;
    if (auto* p = get_registered_ops<C>(t)) return p;
    return get_native_ops<C>(t);
  }

  static const registry_ref& registry(const meta::type& t) noexcept {
    return t.registry_;
  }

  template<access_mode Access>
  static auto data(const basic_instance<Access>& source) noexcept
      -> access_pointer_t<void, Access>;
};
```

`type` 和 `basic_instance` 仅需 friend `cap::capability_access`；`data()` 对接已有实例存储。若 `type_ops` 是私有实现或不完整类型，应将非模板原生查询移至导出的 `.cpp` 函数，模板仅负责类型转换。

## 5. Facade 与 View 基类

基类不使用 CRTP，不需要具体 Facade 完整定义。采用复制式移动语义：显式声明默认复制操作且不声明移动操作，使右值也复制句柄，避免源句柄残留失去保活的 Ops 指针。若引擎已有安全移动协议，可替换为显式移动并清空源指针。

```cpp
template<class C>
class type_capability_base {
public:
  using capability_type = C;
  using ops_type = typename C::ops_type;
  template<access_mode Access> using view_type = view_of_t<C, Access>;

  type_capability_base() = default;
  type_capability_base(const type_capability_base&) = default;
  type_capability_base& operator=(const type_capability_base&) = default;
  explicit type_capability_base(meta::type t)
      : type_(std::move(t)), ops_(capability_access::get_ops<C>(type_)) {}

  bool valid() const noexcept { return bool(type_) && ops_; }
  explicit operator bool() const noexcept { return valid(); }
  meta::type get_type() const { return valid() ? type_ : meta::type{}; }

  template<access_mode Access>
    requires (!std::is_void_v<view_type<Access>>)
  view_type<Access> bind(basic_instance<Access> source) const {
    if (!valid() || !source || !(source.get_type() == type_)) return {};
    return view_type<Access>{std::move(source)};
  }
protected:
  const ops_type* ops() const noexcept { return valid() ? ops_ : nullptr; }
  const registry_ref& registry() const noexcept {
    return capability_access::registry(type_);
  }
private:
  meta::type type_{};
  const ops_type* ops_{};
};

template<class C, access_mode Access>
class type_capability_view_base {
public:
  using capability_type = C;
  using ops_type = typename C::ops_type;
  using instance_type = basic_instance<Access>;
  using pointer = access_pointer_t<void, Access>;
  static_assert(Access == access_mode::read_only ||
                Access == access_mode::read_write);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;

  type_capability_view_base() = default;
  type_capability_view_base(const type_capability_view_base&) = default;
  type_capability_view_base& operator=(const type_capability_view_base&) = default;
  bool valid() const noexcept { return bool(source_) && ops_; }
  explicit operator bool() const noexcept { return valid(); }
  meta::type get_type() const { return valid() ? source_.get_type() : meta::type{}; }
  instance_type get_instance() const { return valid() ? source_ : instance_type{}; }
  auto as_const() const -> view_of_t<C, access_mode::read_only> {
    if (!valid()) return {};
    return view_of_t<C, access_mode::read_only>{source_.as_const()};
  }
protected:
  explicit type_capability_view_base(instance_type source)
      : source_(std::move(source)),
        ops_(source_ ? capability_access::get_ops<C>(source_.get_type()) : nullptr) {}
  const ops_type* ops() const noexcept { return valid() ? ops_ : nullptr; }
  pointer data() const noexcept {
    return valid() ? capability_access::data(source_) : nullptr;
  }
  registry_ref registry() const {
    auto t = source_.get_type();
    return capability_access::registry(t);
  }
private:
  instance_type source_{};
  const ops_type* ops_{};
};
```

`bind()` 要求同 registry、同精确类型；假设现有 `type::operator==` 满足该契约，否则须额外比较 registry 身份及原生类型身份。禁止隐式基类转换和任意 Ops 指针注入。View 重新查询冻结 Ops，不重复保存 type；前提是 instance 保活元数据。`Access == access_mode::read_write` 表示允许可变访问，而非所有修改操作均受支持。所有实例级 Contract 必须提供只读 View，供 `as_const()` 降级使用；纯类型级 Contract 不实例化 View 基类。

统一访问命名（与 `gneiss-meta-value-access-v1.md` 一致）：所有 View 使用 `access_mode Access`、`access` 和 `is_mutable`，采用 shallow const；`data()`、`get_instance()`、`capability<C>()` 传播当前权限，`as_const()` 显式降级。修改操作使用 `requires mutable_access<Access>`，具体支持情况用 `can_set()` 等表达。若能力提供逻辑值借用接口，`try_borrow()` 保留当前权限，`try_borrow_const()` 强制只读，检测函数分别为 `borrowable()` 和 `const_borrowable()`；不允许自动降级或 const_cast 提权。any 的 const 限定与借用句柄不同，详见配套文档。

## 6. type 与 basic_instance 接入

```cpp
// type 的成员
template<class C>
[[nodiscard]] auto capability() const -> typename C::facade_type {
  using F = typename C::facade_type;
  static_assert(std::constructible_from<F, meta::type>);
  return F{*this};
}

// basic_instance<Access> 的成员
template<class C>
  requires (!std::is_void_v<cap::view_of_t<C, Access>>)
[[nodiscard]] auto capability() const -> cap::view_of_t<C, Access> {
  return get_type().template capability<C>().bind(*this);
}
```

类型级 Contract 可以省略 `view_type`；此时 instance 查询不参与重载。保留原有 `type` 成员布局、`extension<T>()`、`registered()` 等语义。

## 7. Traits 发现与静态生成

### 7.1 声明方式

```cpp
// 默认 Traits
using A = capability_list<asset::cap::reference>;
// 显式 Traits
using B = capability_list<capability_binding<asset::cap::reference, MyTraits>>;
```

Builtin List 是候选集合，disabled 正常跳过。Static List 是明确声明，disabled 或无效 Model 必须编译失败。启用的 Traits 统一提供 `enabled = true` 和 `value_type`；原有 `representation_traits<guid>` 需补充 `using value_type = guid`。

### 7.2 编译期实现

```cpp
namespace detail {
template<class T, class Entry> struct resolve_binding {
  using type = capability_binding<Entry, default_traits_t<Entry, T>>;
};
template<class T, class C, class Traits>
struct resolve_binding<T, capability_binding<C, Traits>> {
  using type = capability_binding<C, Traits>;
};
template<class T, class E>
using resolve_binding_t = typename resolve_binding<T, E>::type;

template<class... Lists> struct concat;
template<> struct concat<> { using type = capability_list<>; };
template<class... A> struct concat<capability_list<A...>> {
  using type = capability_list<A...>;
};
template<class... A, class... B, class... Rest>
struct concat<capability_list<A...>, capability_list<B...>, Rest...>
    : concat<capability_list<A..., B...>, Rest...> {};
template<class... L> using concat_t = typename concat<L...>::type;

template<class T, class List> struct resolve_list;
template<class T, class... E>
struct resolve_list<T, capability_list<E...>> {
  using type = capability_list<resolve_binding_t<T, E>...>;
};

template<class B> using contract_t = typename B::capability_type;
template<class C, class List> struct contains;
template<class C, class... B>
struct contains<C, capability_list<B...>>
    : std::bool_constant<(std::same_as<C, contract_t<B>> || ...)> {};
template<class List> struct unique;
template<> struct unique<capability_list<>> : std::true_type {};
template<class B, class... Rest>
struct unique<capability_list<B, Rest...>> : std::bool_constant<
    !contains<contract_t<B>, capability_list<Rest...>>::value &&
    unique<capability_list<Rest...>>::value> {};

template<class T, class C, class Explicit>
consteval auto builtin_entry() {
  if constexpr (contains<C, Explicit>::value) {
    return capability_list<>{}; // explicit overrides default
  } else if constexpr (requires { typename default_traits_t<C, T>; }) {
    using Traits = default_traits_t<C, T>;
    if constexpr (Traits::enabled)
      return capability_list<capability_binding<C, Traits>>{};
    else return capability_list<>{};
  } else return capability_list<>{};
}

template<class T, class Explicit, class... C>
auto discover_builtin(capability_list<C...>)
    -> concat_t<decltype(builtin_entry<T, C, Explicit>())...>;

// 仅包含实际存在的内置 Contract，按项目调整。
using builtin_capabilities = capability_list<
    representation, sequence, associative, variant, enumeration>;

template<class T> struct static_capabilities {
  using explicit_list = typename resolve_list<T,
      typename static_capability_traits<T>::type>::type;
  static_assert(unique<explicit_list>::value, "Duplicate static capability");
  using builtin_list = decltype(discover_builtin<T, explicit_list>(builtin_capabilities{}));
  using type = concat_t<explicit_list, builtin_list>;
  static_assert(unique<type>::value, "Duplicate capability contract");
};

template<class T, class B>
consteval bool validate_binding() {
  using C = contract_t<B>;
  using Traits = typename B::traits_type;
  using Ops = typename C::ops_type;
  static_assert(Traits::enabled, "Disabled traits");
  static_assert(std::same_as<T, typename Traits::value_type>, "Wrong value type");
  static_assert(capability_ops<Ops>);
  static_assert(std::same_as<decltype((capability_model<C, Traits>::ops)), const Ops&>);
  static_assert(capability_model<C, Traits>::ops.valid());
  return true;
}

template<class T, class B>
const void* query_binding(gneiss::type_id id) noexcept {
  static_assert(validate_binding<T, B>());
  using C = contract_t<B>;
  using Traits = typename B::traits_type;
  return id == capability_id<C>()
      ? std::addressof(capability_model<C, Traits>::ops) : nullptr;
}
template<class T, class... B>
const void* query_list(gneiss::type_id id, capability_list<B...>) noexcept {
  const void* result = nullptr;
  (void)((result = query_binding<T, B>(id)) || ...);
  return result;
}
template<class T>
const void* query_static_capability(gneiss::type_id id) noexcept {
  using U = std::remove_cvref_t<T>;
  return query_list<U>(id, typename static_capabilities<U>::type{});
}
} // detail
```

在现有 `type_ops_of<T>()` 的初始化器中加入 `.query_capability = &cap::detail::query_static_capability<std::remove_cvref_t<T>>`。查询复杂度 O(启用能力数量)，无动态分配；空列表返回 nullptr。所有 traits 特化必须在首次实例化前可见，跨编译单元一致。

## 8. 注册级扩展

```cpp
// type_builder<T> 成员声明
template<class C> type_builder& capability();
template<class C, class Traits> type_builder& capability();
template<class C> type_builder& capability(typename C::ops_type ops);

// 实现骨架
template<class T> template<class C>
type_builder<T>& type_builder<T>::capability() {
  return capability<C, cap::default_traits_t<C, T>>();
}
template<class T> template<class C, class Traits>
type_builder<T>& type_builder<T>::capability() {
  static_assert(cap::detail::validate_binding<T, cap::capability_binding<C, Traits>>());
  return capability<C>(cap::capability_model<C, Traits>::ops);
}
template<class T> template<class C>
type_builder<T>& type_builder<T>::capability(typename C::ops_type ops) {
  // 必须接入实际 builder 的错误传播机制：
  // validate_mutable_builder(); validate_ops(ops.valid());
  // reject_duplicate_contract<C>(); reject_native_contract<T, C>();
  // 上述检查失败不得继续写入。
  return extension(cap::capability_extension<C>{std::move(ops)});
}
```

最后一个重载是集成骨架，不是已完成验证的实现。直接 Ops 绑定属于可信 SPI，调用者必须保证擦除函数确实接受 T。通用 extension 写入入口也必须禁止绕过 capability 验证（例如保留内部扩展类型，或统一在冻结阶段校验）。

建议 `registry_builder::extend_type<T>()` 仅扩展已存在记录；先注册所有类型，再执行各模块绑定，最后 freeze。不同模块可以独立绑定不同 Contract；相同 Contract 重复绑定报错。注册级绑定不得覆盖原生能力。冻结后禁止修改。

## 9. 完整示例：Asset Reference

```cpp
namespace gneiss::asset::cap {
struct reference_ops {
  meta::type (*target_type)(const meta::registry_ref&){};
  guid (*get)(const void*){};
  result<void> (*set)(void*, guid){};
  constexpr bool valid() const noexcept { return target_type && get; }
};

class reference_facade;
template<meta::access_mode Access> class reference_view;
template<class T> struct reference_traits;

struct reference {
  using ops_type = reference_ops;
  using facade_type = reference_facade;
  template<meta::access_mode Access> using view_type = reference_view<Access>;
  template<class T> using traits_type = reference_traits<T>;
};

class reference_facade final : public meta::cap::type_capability_base<reference> {
  using base = meta::cap::type_capability_base<reference>;
public:
  using base::base;
  meta::type target_type() const {
    return valid() ? ops()->target_type(registry()) : meta::type{};
  }
  bool can_set() const noexcept { auto* p = ops(); return p && p->set; }
};

template<meta::access_mode Access>
class reference_view final : public meta::cap::type_capability_view_base<reference, Access> {
  using base = meta::cap::type_capability_view_base<reference, Access>;
public:
  reference_view() = default;
  explicit reference_view(meta::basic_instance<Access> source) : base(std::move(source)) {}
  guid get() const { assert(this->valid()); return this->ops()->get(this->data()); }
  bool can_set() const noexcept {
    auto* p = this->ops(); return meta::is_mutable_v<Access> && p && p->set;
  }
  result<void> set(guid id) const requires meta::mutable_access<Access> {
    if (!can_set()) return error::unsupported;
    return this->ops()->set(this->data(), id);
  }
};

template<class T> struct reference_traits { static constexpr bool enabled = false; };
template<class Ref, class Asset> struct reference_traits_impl {
  static constexpr bool enabled = true;
  using value_type = Ref;
  using asset_type = Asset;
  static guid get(const Ref& value) { return value.id(); }
  static result<void> set(Ref& value, guid id) { value.set_id(id); return {}; }
};
template<class T> struct reference_traits<asset::ref<T>>
    : reference_traits_impl<asset::ref<T>, T> {};
} // namespace gneiss::asset::cap

namespace gneiss::meta::cap {
template<class Traits>
struct capability_model<asset::cap::reference, Traits> {
  using T = typename Traits::value_type;
  using Ops = asset::cap::reference_ops;
  static_assert(requires(const T& value) {
    typename Traits::asset_type;
    { Traits::get(value) } -> std::same_as<guid>;
  });
private:
  static consteval auto make_set() -> decltype(Ops::set) {
    if constexpr (requires(T& value, guid id) { Traits::set(value, id); }) {
      static_assert(requires(T& value, guid id) {
        { Traits::set(value, id) } -> std::same_as<result<void>>;
      });
      return +[](void* p, guid id) -> result<void> {
        return Traits::set(*static_cast<T*>(p), id);
      };
    } else return nullptr;
  }
public:
  inline static constexpr Ops ops{
    .target_type = [](const registry_ref& r) -> meta::type {
      return meta::resolve<typename Traits::asset_type>(r);
    },
    .get = [](const void* p) -> guid { return Traits::get(*static_cast<const T*>(p)); },
    .set = make_set()
  };
  static_assert(ops.valid());
};

template<class T> struct static_capability_traits<asset::ref<T>> {
  using type = capability_list<asset::cap::reference>;
};
} // namespace gneiss::meta::cap
```

使用示例（`resolve` 和实例构造函数以现有引擎接口为准）：

```cpp
using C = asset::cap::reference;
auto t = meta::resolve<asset::ref<texture>>(registry);
auto f = t.capability<C>();
if (f) { auto target = f.target_type(); }
auto v = instance.capability<C>();
if (v && v.can_set()) { auto result = v.set(asset_id); /* handle result */ }
```

## 10. 自定义能力扩展指南

| 场景 | 操作 |
|---|---|
| 内置 Representation | 特化 `representation_traits<T>`，无需额外列表 |
| 自有模板类型 | 定义 Contract、Ops、Facade、可选 View、Traits、Model；偏特化静态列表 |
| 第三方类型 | 定义 Traits，冻结前 `extend_type<T>().capability<C>()` |
| 多种适配实现 | `capability<C, CustomTraits>()` 或静态显式 Binding |
| 纯类型级元数据 | Contract 省略 View/Traits，直接绑定 Ops |
| 通用 Inspector / 序列化 | 消费已有能力，不必生成新的底层能力 |

纯元数据能力示例：

```cpp
struct component_ops {
  bool singleton{};
  constexpr bool valid() const noexcept { return true; }
};
class component_facade;
struct component {
  using ops_type = component_ops;
  using facade_type = component_facade;
};
class component_facade : public meta::cap::type_capability_base<component> {
  using base = meta::cap::type_capability_base<component>;
public:
  using base::base;
  bool is_singleton() const noexcept { return valid() && ops()->singleton; }
};
// builder.extend_type<transform>().capability<component>({true});
```

静态列表只能定义一次，由类型所有者或统一适配层维护。独立模块不应各自特化同一个列表。Registry Binding 仍需在具体 T 可见处实例化；不能凭擦除后的 type_id 生成未知模板。运行时通用推导留在消费模块，未来按需求增加 resolver。

## 11. 契约与错误处理

| 情况 | 处理 |
|---|---|
| 空 type / 不支持能力 | 空 Facade |
| 空 instance / 不匹配 bind | 空 View |
| 可选操作缺失 | `can_xxx()` false，调用返回 unsupported |
| 直接值读取 | 有效句柄是前置条件，Debug assert |
| 显式 disabled / 错误 value_type / Model 无效 | 编译错误 |
| 静态列表重复 Contract | 编译错误 |
| 显式静态与内置重复 | 显式静态优先 |
| 注册重复或覆盖原生 | 注册错误 |
| 跨 registry bind | 拒绝 |

Ops 发布前必须验证 `valid()`；静态 Model 用 static_assert，注册级在绑定或冻结阶段验证。必要操作参与 valid，可选操作不参与。异常策略沿用引擎现有约定；不要无条件 noexcept 包装可能抛出的操作。GUID nil 是有效值，不用于表示无效 View。

Facade 持有 type 保活 registry；View 持有 instance 保活元数据但借用对象。容器结构变化可能使元素 View 失效。原生 Ops 为静态存储，注册 Ops 由冻结 registry 持有。查询只读且无需额外锁；对象操作的线程安全由对象自身负责。模块卸载前必须释放相关句柄或保活模块代码。

## 12. 建议文件布局

```text
meta/
  access_mode.hpp        # shared access policy
  type.hpp / type_ops.hpp / instance.hpp
  registry_builder.hpp / type_builder.hpp
  cap/
    contract.hpp          # concepts, view_of, identity
    binding.hpp           # list, binding, static traits
    model.hpp             # customization point
    access.hpp            # SPI, extension
    type_capability_base.hpp
    type_capability_view_base.hpp
    representation.hpp / sequence.hpp / ...
  detail/
    builtin_capabilities.hpp
    capability_discovery.hpp
    capability_query.hpp
asset/
  ref.hpp
  cap/reference.hpp       # contract, ops, facade, view
  cap/reference_traits.hpp
  cap/reference_model.hpp
  cap/reference_adapter.hpp
```

适配头文件必须在任何相关 `type_ops_of<T>()` 实例化前统一包含。避免因 include 顺序或宏造成不同编译单元静态能力集合不一致。

## 13. 实施顺序与验收

- [ ] 先迁移共享 access_mode，核对旧 bool Const / Mutable 的相反语义。
- [ ] 验证外部 Contract 的 view_type 接受 access_mode，旧 bool 参数不再匹配。
- [ ] 实现 Contract、关联类型解析、统一 type_ops 查询和 SPI。
- [ ] 实现 Facade/View 基类，验证无 View Contract 可编译。
- [ ] 迁移 representation 与 sequence，保留未注册类型支持。
- [ ] 实现静态列表解析、重复检查、显式覆盖内置规则。
- [ ] 接入 registry 增量绑定、冻结验证及错误传播。
- [ ] 在 Asset 模块独立实现 reference，确认 Meta 无反向依赖。
- [ ] 测试两个 Contract 共享 Ops 类型但独立绑定。
- [ ] 测试 View 的 as_const() 单向降级及访问权限传播。
- [ ] 测试只读 View 不存在 set；可变 View 缺失 set 时返回 unsupported。
- [ ] 测试跨 registry bind、空句柄、移动/复制及元数据保活。
- [ ] 测试目标类型查询传播 registry 上下文。
- [ ] 测试重复注册、原生覆盖、extension 绕过均被拒绝。
- [ ] 多编译单元及动态模块测试 type_id 一致性；验证 Emscripten 构建。

## 14. 实现前需确认的事项

本文是 API 设计与实现骨架，并非已编译验证的完整库。尚未获得完整 Gneiss 源码，因此 `registry_ref`、`resolve<T>()`、`basic_instance::data()`、builder 错误传播、`type::operator==` 的精确语义需要实际对接。注册检查不能停留在注释。复制式移动、extend-only、显式静态优先以及同 SDK ABI 是本文选定的 V1 策略；若已有引擎约定不同，应在实施前统一。
