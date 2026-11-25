# Gneiss Meta — Instance, Any & Value Ref V1

状态：设计草案（C++20，access_mode 统一修订）

配套文档：`gneiss-meta-capability-v1.md`（Capability Contract）

## 1. 目标与非目标

统一反射中的真实对象访问、临时值传递、逻辑属性访问，支持直接成员、按值 getter、引用 getter、setter、容器代理元素及嵌套编辑。Meta 不依赖 Asset、Scene、Editor；支持多个冻结 registry，默认由 Engine 共享一个主 registry。

不将所有对象访问改成拥有型容器；不引入隐式写回、全局 registry、自动数值转换、通用事务或跨线程同步。本文代码为接口和实现骨架，不是独立可编译库；`result`、错误枚举、type factory 等应对齐现有源码。

## 2. 类型分工

| 类型 | 表达 | 生命周期 | 可变性 |
|---|---|---|---|
| `basic_instance<Access>` | 已存在的真实 C++ 对象 | 借用 | 编译期 |
| `any` | 真实对象的拥有或借用值 | 由存储模式决定 | 运行时 |
| `basic_value_ref<Access>` | 可读取/写入的逻辑位置 | 借用宿主 | 编译期上限 + 运行时操作能力 |
| `property` | 属性元数据及访问协议 | registry 元数据 | 由注册策略决定 |

```text
property.bind(object) / sequence.element(index)
                  |
              value_ref
          get / set / borrow
             /          \
           any        instance
            |             |
        try_borrow        |
            +-------------+
                   |
             capability view
```

`instance` 不依赖 `any`；`any` 依赖 `instance`；`value_ref` 依赖两者。Capability View 仍持有 instance，不负责拥有值或写回。

### 2.1 统一访问命名规范

| 名称 | 语义 |
|---|---|
| `access_mode Access` / `is_mutable` | read_write 表示允许可变访问；不保证具体写操作存在 |
| `instance` / `const_instance` | 可变 / 只读真实对象借用 |
| `value_ref` / `const_value_ref` | 可变 / 只读逻辑位置 |
| `try_borrow()` | 保留当前访问权限；无法按该权限借用时返回无效句柄，不自动降级 |
| `try_borrow_const()` | 显式请求只读借用 |
| `borrowable()` / `const_borrowable()` | 分别对应上述两个借用入口的支持情况 |
| `as_const()` | 将借用句柄降级为只读 |
| `writable()` / `can_set()` 等 | 逻辑写入或具体操作支持情况 |

借用句柄采用 shallow const；any 的 const 限定则限制其对外访问权限。模板参数统一使用 `access_mode Access`，不再使用布尔访问参数。迁移时按旧参数实际语义映射，不可机械替换 true/false。`get()` 仍只返回只读借用或独立拥有值，不因借用接口改名而暴露可变属性。

### 2.2 共享访问权限协议

建议在 `meta/access_mode.hpp` 定义以下公共工具，由 instance、value_ref、Capability Contract 和 any 共同使用。仅支持两种权限，不将有效性、可寻址性或 setter 支持情况编码为额外枚举值。

```cpp
#include <cstdint>
#include <type_traits>

namespace gneiss::meta {
enum class access_mode : std::uint8_t {
  read_only,
  read_write
};

template<access_mode Access>
inline constexpr bool is_mutable_v = Access == access_mode::read_write;

template<access_mode Access>
inline constexpr bool is_const_v = Access == access_mode::read_only;

template<access_mode Access>
concept mutable_access = is_mutable_v<Access>;

template<class T, access_mode Access>
using access_type_t = std::conditional_t<is_mutable_v<Access>, T, std::add_const_t<T>>;

template<class T, access_mode Access>
using access_pointer_t = access_type_t<T, Access>*;

template<class T, access_mode Access>
using access_reference_t = access_type_t<T, Access>&;

template<class T>
inline constexpr access_mode access_mode_of_v =
    std::is_const_v<std::remove_reference_t<T>>
        ? access_mode::read_only : access_mode::read_write;
}
```

类型工具以非引用对象类型为输入（pointer 工具也支持 void），不得移除已有 const。各借用句柄公开 `static constexpr access_mode access` 与 `is_mutable`，并拒绝非上述两种枚举值（例如通过 static_cast 构造的非法值）。any 使用运行时 `access()`，不增加模板参数或重复存储权限字段。

迁移映射：旧 `Mutable=true` / `Const=false` 对应 read_write；旧 `Mutable=false` / `Const=true` 对应 read_only。所有 template template parameter、特化、requires、显式实例化和外部适配器必须同步迁移。公共别名和借用函数名称保持不变。此修改改变模板类型身份，所有相关模块需重新编译。

## 3. Instance

### 3.1 公共接口

```cpp
namespace gneiss::meta {
template<access_mode Access>
class basic_instance {
public:
  using pointer = access_pointer_t<void, Access>;
  static_assert(Access == access_mode::read_only ||
                Access == access_mode::read_write);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  basic_instance() noexcept = default;
  bool valid() const noexcept;
  explicit operator bool() const noexcept { return valid(); }
  meta::type get_type() const;
  pointer data() const noexcept;
  template<class T>
  auto try_cast() const noexcept
      -> access_pointer_t<T, Access>;
  basic_instance<access_mode::read_only> as_const() const;
  operator basic_instance<access_mode::read_only>() const requires mutable_access<Access>;
  template<class C>
    requires requires { typename C::template view_type<Access>; }
          && (!std::is_void_v<typename C::template view_type<Access>>)
  auto capability() const -> typename C::template view_type<Access>;
private:
  friend struct detail::instance_factory;
  meta::type type_{};
  pointer data_{};
};
using instance = basic_instance<access_mode::read_write>;
using const_instance = basic_instance<access_mode::read_only>;

template<class T> requires (!std::is_volatile_v<T>)
auto make_instance(const registry_ref& registry, T& object)
    -> basic_instance<access_mode_of_v<T>>;
}
```

### 3.2 不变量与实现

- 有效实例必须有有效 type 和非空对象地址；未注册类型仍可有效。
- 工厂以 `resolve<remove_cv_t<T>>(registry)` 构造 type，保存 `std::addressof(object)`；拒绝 volatile 和临时值。禁止公开接受任意 type + void* 的不安全组合。
- `try_cast<T>` V1 仅支持精确 C++ 类型身份（不依赖 registry 相等）；限制 T 为非 cv 对象类型。继承转换需要独立的受验证地址调整协议，不能直接 static_cast 擦除地址。
- const 句柄对象不等于 const 被引用对象；可变 instance 的 const 成员函数可以返回 void*。只允许 read_write -> read_only 转换。
- type 句柄保活 registry 元数据，不保活对象。对象销毁、容器重分配、宿主迁移均可能使借用失效；`valid()` 不是悬空检测。
- move 后源句柄必须安全失效，或采用明确的复制式句柄移动语义。

## 4. Any

### 4.1 所有权模型

```cpp
enum class any_storage_kind : uint8_t {
  empty, owned, borrowed, const_borrowed
};
```

owned 表示拥有非 cv 对象；const_borrowed 不可获得可变访问。只读宿主的按值 getter 仍可产生可修改的独立值。any 为 move-only；clone 始终尝试创建独立拥有值，借用复制不等于 clone。

### 4.2 公共 API

```cpp
class any {
public:
  any() noexcept = default;
  any(any&&) noexcept;
  any& operator=(any&&) noexcept;
  any(const any&) = delete;
  any& operator=(const any&) = delete;
  ~any();

  template<class T, class... Args>
  static result<any> make(const registry_ref&, Args&&...);
  template<class T, class F>
  static result<any> generate(const registry_ref&, F&& factory);
  static any borrow(instance);
  static any borrow(const_instance);
  bool valid() const noexcept;
  explicit operator bool() const noexcept;
  any_storage_kind storage_kind() const noexcept;
  bool owns_value() const noexcept;
  access_mode access() const noexcept;
  bool is_mutable() const noexcept;
  meta::type get_type() const;
  instance try_borrow() &;
  const_instance try_borrow() const &;
  const_instance try_borrow_const() const &;
  instance try_borrow() && = delete;
  const_instance try_borrow() const && = delete;
  const_instance try_borrow_const() const && = delete;
  bool borrowable() noexcept; // 可变借用
  bool borrowable() const noexcept; // 只读借用
  bool const_borrowable() const noexcept;
  template<class T> T* try_cast() &;
  template<class T> const T* try_cast() const &;
  template<class T> const T* try_cast_const() const &;
  template<class T> T* try_cast() && = delete;
  template<class T> const T* try_cast() const && = delete;
  template<class T> const T* try_cast_const() const && = delete;
  result<any> clone() const;
  void reset() noexcept;
};
```

不提供万能构造函数、隐式借用转换、直接 capability 查询。非 const 左值 any 的 try_borrow() 请求可变借用，const 左值请求只读借用；try_borrow_const() 始终只读。try_cast 同样传播权限，委托对应借用句柄的精确类型转换。静态 borrow(instance) 工厂仍用于创建借用型 any。

| 存储模式 | 非 const try_borrow() | const try_borrow() / try_borrow_const() |
|---|---|---|
| empty | 无效 | 无效 |
| owned / borrowed | instance | const_instance |
| const_borrowed | 无效 | const_instance |

`access()` 描述底层存储权限：owned / borrowed 为 read_write，const_borrowed / empty 为 read_only；空值仍须通过 valid() 判断。`is_mutable()` 等价于 access() == access_mode::read_write。const any 不改变底层权限，但其接口只允许只读访问。

borrowable() 的两个重载分别检查 valid() && is_mutable() 与 valid()；const_borrowable() 检查 valid()。const any 不提供可变借用，即使 is_mutable() 表示底层存储可变。空 any 的 clone 建议返回 invalid_value；函数 void 返回可使用成功的空 any，与 result 失败区分。

### 4.3 生命周期操作

建议复用原生 type_ops（而非 registry 扩展）中的对象生命周期描述：

```cpp
struct lifecycle_ops {
  size_t size;
  size_t alignment;
  void (*destroy)(void*) noexcept;
  result<void> (*copy_construct)(void* dst, const void* src);
  void (*relocate_nothrow)(void* dst, void* src) noexcept;
};
```

copy_construct 在不支持复制时为空；失败时 dst 不包含活对象。relocate_nothrow 仅为可无异常移动构造且可无异常析构的类型生成，执行构造 dst 再析构 src。禁止对非平凡类型 memcpy。析构必须不抛出。size/alignment 与真实类型匹配。分配和释放策略由 any 管理，不由 registry 决定。

```cpp
template<class T>
void relocate(void* dst, void* src) noexcept {
  static_assert(std::is_nothrow_move_constructible_v<T>);
  std::construct_at(static_cast<T*>(dst),
                    std::move(*static_cast<T*>(src)));
  std::destroy_at(static_cast<T*>(src));
}
```

### 4.4 存储实现

内部可使用 `detail::owned_storage`，不公开独立 value 类型。示意：

```cpp
class any {
  meta::type type_;
  const lifecycle_ops* life_{};
  enum class mode { empty, inline_owned, heap_owned, borrowed, const_borrowed };
  mode mode_{mode::empty};
  static constexpr size_t inline_size = 32; // 初始候选，需基准测试
  alignas(std::max_align_t) std::byte buffer_[inline_size];
  const void* address_{}; // 可变访问仅在模式允许时恢复 void*
};
```

- inline 条件：size <= buffer 容量，alignment <= buffer 对齐且 relocate_nothrow 存在。
- heap 使用匹配的 aligned operator new/delete（或同一 allocator）；支持 over-aligned、不可移动对象。
- make 先解析 type，再分配并构造；成功后发布 mode；失败释放未构造存储。异常构建将构造/分配异常转换为项目错误；无异常构建须单独明确 OOM 策略。
- generate 直接在目标存储执行 `::new (dst) T(factory())`，factory 精确返回 T prvalue，利用 C++17 保证的复制消除支持不可移动 getter 返回值。不能经由转发参数再次移动。
- move heap/borrowed 转移地址和元数据；move inline 调用 relocate_nothrow 并重新绑定 address；源清空且不重复析构。先处理自移动；registry 保活必须覆盖析构调用。
- reset 仅销毁 owned，heap 再释放，最后清空 type 和指针。借用模式不析构宿主。
- clone 从只读地址调用 copy_construct，保持原 registry，结果始终 owned；不支持复制返回错误。构造失败不能发布有效对象。

建议统一规定 any 移动、reset、析构后此前取得的 instance/view 不保证有效，即使某些 heap 模式实际保持地址。右值访问删除只能减少悬空风险，不能提供完整生命周期安全。

## 5. Value Ref

### 5.1 语义

value_ref 是逻辑位置，不保证有真实地址，也不是拥有值。它可以描述成员、getter/setter、容器索引或代理。`get()` 返回只读借用或 owned 快照；`set()` 明确写回；`try_borrow()` 只返回真实对象借用。value_ref 自身不隐式提交，不在析构时调用 setter。

### 5.2 公共 API

```cpp
template<access_mode Access>
class basic_value_ref {
public:
  static_assert(Access == access_mode::read_only ||
                Access == access_mode::read_write);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  basic_value_ref() noexcept = default;
  bool valid() const noexcept;
  explicit operator bool() const noexcept;
  meta::type get_type() const;
  bool readable() const noexcept;
  bool writable() const noexcept;
  bool borrowable() const noexcept;
  bool const_borrowable() const noexcept;
  result<any> get() const;
  result<any> copy() const;
  result<void> set(const_instance value) const requires mutable_access<Access>;
  basic_instance<Access> try_borrow() const;
  const_instance try_borrow_const() const;
  basic_value_ref<access_mode::read_only> as_const() const;
  template<class F>
  result<void> modify(F&& callback) const requires mutable_access<Access>;
  template<class F>
  result<void> modify_copy(F&& callback) const requires mutable_access<Access>;
};
using value_ref = basic_value_ref<access_mode::read_write>;
using const_value_ref = basic_value_ref<access_mode::read_only>;
```

Access 是权限上限，不保证 setter 存在。只读 value_ref 的 writable() 必须为 false；borrowable() 与 const_borrowable() 等价。可变 value_ref 可能只支持只读借用，此时 borrowable() 为 false，const_borrowable() 为 true。有效位置可以只写不可读。copy 对 owned get 直接转移，对 borrowed get 调用 clone。get 不允许返回 mutable borrowed，即使宿主可变；owned 可编辑。

### 5.3 类型擦除上下文

V1 使用有限、按值保存的 locator，而不是指向栈上代理的 void*。示意：

```cpp
struct value_locator {
  const void* descriptor{}; // 冻结元数据，或静态描述符
  size_t index{};           // 容器位置
};
struct value_ref_ops {
  result<any> (*get)(const_instance, const value_locator&){};
  result<void> (*set)(instance, const value_locator&, const_instance){};
  const_instance (*borrow_const)(const_instance, const value_locator&){};
  instance (*borrow)(instance, const value_locator&){};
};
template<access_mode Access>
class basic_value_ref {
  basic_instance<Access> host_;
  meta::type value_type_;
  value_locator locator_;
  const value_ref_ops* ops_{};
  // ... public API above
};
```

这是内部表示建议，不是公共 ABI。descriptor 必须由 host 的 registry 保活或拥有静态生命周期；不能指向临时 property facade、临时 proxy 或临时 iterator。若元数据属于其他所有者，必须显式保活或拒绝绑定。locator 只用于当前有限场景；复杂 map key/脚本路径可在后续增加专用拥有上下文，不强行塞进 size_t。

V1 get 仅支持可从 const 宿主读取的访问器；非 const getter 若有需求，另加 get_mutable 槽，不能通过 const_cast 绕过。只读转换保留 locator 和 ops，转换 host；公开方法按 Access 约束写入。

### 5.4 操作实现

```cpp
// 省略命名空间及项目错误适配
result<any> get() const {
  if (!valid() || !ops_->get) return error::unsupported;
  return ops_->get(host_.as_const(), locator_);
}
result<any> copy() const {
  auto v = get();
  if (!v) return v.error();
  if (v->owns_value()) return std::move(*v);
  return v->clone();
}
```

set 检查有效宿主、写权限、输入有效性、精确 C++ 类型身份；V1 建议拒绝不同非空 registry 的输入，或显式重绑定后再写入。回调必须使用宿主 registry 构造返回值；检查返回值类型符合 value_type。borrow 失败返回无效 instance，越界等需要诊断的场景通过 get/set 返回具体错误。readable 等表示操作支持，不保证当前索引有效或 setter 成功。

借用分发示意（以下为 basic_value_ref<Access> 的成员）：

```cpp
bool borrowable() const noexcept {
  if constexpr (mutable_access<Access>) return valid() && ops_->borrow;
  else return const_borrowable();
}
bool const_borrowable() const noexcept {
  return valid() && ops_->borrow_const;
}
basic_instance<Access> try_borrow() const {
  if constexpr (mutable_access<Access>) {
    if (!borrowable()) return {};
    return ops_->borrow(host_, locator_);
  } else {
    return try_borrow_const();
  }
}
const_instance try_borrow_const() const {
  if (!const_borrowable()) return {};
  return ops_->borrow_const(host_.as_const(), locator_);
}
```

以上回调返回值仍须满足类型、registry 与生命周期契约。borrowable 只描述支持情况，不保证动态位置有效。

### 5.5 编辑协议

```cpp
template<class F>
result<void> modify_copy(F&& f) const requires mutable_access<Access> {
  if (!writable()) return error::unsupported;
  auto v = copy();
  if (!v) return v.error();
  auto dst = v->try_borrow();
  if (!dst) return error::unsupported;
  auto r = std::invoke(std::forward<F>(f), dst);
  if (!r) return r.error();
  return set(v->try_borrow_const());
}
template<class F>
result<void> modify(F&& f) const requires mutable_access<Access> {
  if (auto dst = try_borrow())
    return std::invoke(std::forward<F>(f), dst);
  return modify_copy(std::forward<F>(f));
}
```

callback 返回 result<void>，不得保存临时借用或在编辑期间使宿主失效。modify 的直接借用路径可能部分修改后失败；modify_copy 在 setter 前不直接修改宿主，但浅复制对象可能共享外部资源，setter 也可能部分失败。因此两者都不是通用事务。需要 Undo/Redo 时由上层保存快照及命令，显式规定 setter 的失败保证。

## 6. Property 集成

```cpp
class property {
public:
  meta::type declaring_type() const;
  meta::type value_type() const;
  bool readable() const noexcept;
  bool writable() const noexcept;
  template<access_mode Access> bool borrowable() const noexcept;
  bool const_borrowable() const noexcept;
  value_ref bind(instance) const;
  const_value_ref bind(const_instance) const;
  result<any> get(const_instance) const;
  result<any> copy(const_instance) const;
  result<void> set(instance, const_instance) const;
  template<access_mode Access>
  basic_instance<Access> try_borrow(basic_instance<Access>) const;
  const_instance try_borrow_const(const_instance) const;
};
```

property 的 borrowable<Access>() 查询注册策略下对应权限的借用支持；const_borrowable() 等价于 borrowable<access_mode::read_only>()。实际宿主有效性由 bind 检查。property 的便捷操作委托 bind 后的 value_ref；不要重复实现两套访问逻辑。bind 验证 declaring type、registry 和宿主地址；继承成员仅在已有可靠基类调整协议时支持。属性记录由冻结 registry 持有。

| 属性 | get | set | mutable borrow |
|---|---|---|---|
| 普通成员 | const borrowed | 赋值（若支持） | 默认允许 |
| const 成员 | const borrowed | 不支持 | 禁止 |
| T getter + setter | owned | setter | 禁止 |
| const T& getter + setter | const borrowed | setter | 禁止 |
| T& getter + setter | const borrowed | setter | 默认禁止 |
| 只读 getter | owned 或 const borrowed | 不支持 | 默认禁止 |
| 仅 setter | 不支持 | setter | 禁止 |

建议注册策略：`automatic`、`copy`、`const_borrow`、`mutable_borrow`。copy 强制独立值并禁用借用入口；mutable_borrow 必须显式允许绕过 setter，且 getter 确实返回可变稳定左值。automatic 对直接成员允许借用，对访问器保守处理。只读策略不能被 可变宿主绕过。

```cpp
builder.register_type<transform>()
  .property<&transform::position>("position")
  .property<&transform::get_rotation, &transform::set_rotation>("rotation");
```

getter model：

```cpp
template<auto Getter, class Object>
result<any> read_getter(const Object& obj, const registry_ref& registry) {
  using R = std::invoke_result_t<decltype(Getter), const Object&>;
  using T = std::remove_cvref_t<R>;
  static_assert(!std::is_void_v<R> && !std::is_rvalue_reference_v<R>);
  if constexpr (std::is_lvalue_reference_v<R>) {
    const T& v = std::invoke(Getter, obj);
    return any::borrow(make_instance(registry, v));
  } else {
    return any::generate<T>(registry, [&]() -> T {
      return std::invoke(Getter, obj);
    });
  }
}
```

引用 getter 必须保证返回引用有效期符合宿主访问契约；不能仅靠返回类型推断生命周期。setter model 检查输入类型后调用 setter；void 返回映射为成功，result<void> 原样传播。按值 setter 需要复制能力；V1 不支持 move-only 消费式 setter，后续增加显式 `set_owned(any&&)`，避免隐式移动借用对象。

## 7. Sequence 与代理元素

保留已有 `at()` 真实借用接口（若其契约如此），新增 `element(index)` 返回逻辑位置，避免破坏现有调用者。也可在重大版本中统一更名。

```cpp
template<access_mode Access>
class sequence_view {
public:
  size_t size() const;
  basic_instance<Access> at(size_t index) const; // 仅真实可借用元素
  basic_value_ref<Access> element(size_t index) const;
};
```

`std::vector<T>` 的 element 可借用真实元素；`std::vector<bool>` 必须读取 bool 值并通过容器索引写回，不保存 proxy 对象地址。

```cpp
// vector<bool> model 的逻辑示例
// 每次 get/set 都重新检查 index < size()
// get: any::make<bool>(registry, static_cast<bool>(vec[index]))
// set: vec[index] = *checked_bool_pointer;
// borrow_const / borrow: nullptr
```

V1 索引 locator 表示当前索引位置，不表示稳定元素身份。插入、删除、重排后旧 locator 不保证指向原元素；宿主销毁必然失效。容器操作期间不得并发访问；可选 generation 检测留待后续。普通容器返回的 instance 还受底层容器引用失效规则约束。

Associative V1 仅支持稳定真实元素借用；代理键/值的通用 locator 后续设计，键必须保持只读以维护容器不变量。

## 8. Capability Contract 集成

```cpp
template<class C, access_mode Access>
class type_capability_view_base {
  basic_instance<Access> source_;
  const typename C::ops_type* ops_{};
};
```

不改变 Contract identity、Traits discovery 或 Model。真实对象通过 instance 绑定；any 必须先获得借用；value_ref 必须通过 get/modify 获取真实对象。禁止 `value_ref.capability<C>()` 隐式创建临时值或隐式写回。

```cpp
auto r = property.bind(object).modify([](instance v) -> result<void> {
  auto ref = v.capability<asset::cap::reference>();
  if (!ref || !ref.can_set()) return error::unsupported;
  return ref.set(new_id); // 示例中 new_id 需由 lambda 捕获
});
```

实际使用 lambda 应捕获 `[new_id]`。任何 View 均不得比其来源对象存活更久。

## 9. 嵌套属性、序列化与 Inspector

```cpp
return position.bind(object).modify_copy([&](instance pos) -> result<void> {
  return x_property.bind(pos).set(new_x.try_borrow_const());
});
```

按值属性必须从内向外提交：修改 x 后提交 position，外层若也是按值属性则继续提交。每层临时 any 必须活到该层 setter 完成。失败逐层传播，不隐式析构提交。

序列化读取优先 `get()`（直接成员无对象复制），保持 any 活到递归完成；反序列化对直接成员可用 modify，对受 setter 约束属性使用 copy/构造新值后 set。不可读但可写属性可以直接 set；不可复制的借用值不能走 copy 路径。Inspector Undo/Redo 使用显式快照，不能把借用 any 当历史值保存。

函数反射可使用 result<any> 返回 void/值/引用；参数 V1 用 const_instance 或 instance，后续单独定义消费式参数与引用绑定，不在 any 中隐藏转换。

## 10. Registry、错误与安全

所有关联 type、返回 any、子 instance 继承宿主 registry；无 registry 的静态反射仍有效。type 的相等语义保持原设计；精确 C++ 类型比较不等于反射上下文相等。registry 冻结后 Ops 不变。动态库必须在所有引用其 Ops、析构函数、对象和元数据的句柄销毁后才能卸载。

建议错误类别（映射到项目现有 error）：invalid_handle、type_mismatch、registry_mismatch、unsupported、not_readable、not_writable、out_of_range、not_copyable、allocation_failed、construction_failed、setter_failed。不要把 nil GUID、0 或空容器当错误哨兵。`valid()` 不检测悬空；线程安全由宿主和上层同步策略负责。

## 11. 文件组织与实施顺序

```text
meta/
  access_mode.hpp
  instance.hpp
  any.hpp / any.cpp
  value_ref.hpp / value_ref.cpp
  property.hpp
  detail/instance_factory.hpp
  detail/owned_storage.hpp
  detail/lifecycle_ops.hpp
  detail/property_model.hpp
  cap/sequence.hpp
  detail/sequence_model.hpp
```

1. 审查并迁移共享 access_mode；核对现有 type_ops、instance、registry_ref、property 及错误传播契约。
2. 实现 any 的 heap 路径和 clone，测试生命周期；再增加 SBO，保持公共 API 不变。
3. 实现 value_ref 与 property.bind，迁移 getter/setter。
4. 实现 sequence.element 和 vector<bool> model。
5. 接入序列化、Inspector 与 Capability；测量分配次数、句柄大小和遍历成本。

## 12. 验收测试

| 测试 | 预期 |
|---|---|
| access_mode 类型工具 | read_only 增加 const；read_write 不移除已有 const；非法模式拒绝 |
| any access() | 与存储模式一致；empty 为 read_only 且无效 |
| mutable/const instance 转换 | 仅单向；const 不暴露 void* |
| 未注册类型 | 原生能力可用 |
| any 借用析构 | 不销毁宿主 |
| owned move/reset | 恰好析构一次；源安全失效 |
| inline/heap/over-aligned | 对齐正确，无泄漏 |
| move-only / immovable | make/generate 支持；clone 报错 |
| clone borrowed | 独立拥有副本 |
| 构造或复制失败 | 无泄漏，无半初始化有效句柄 |
| 右值 any 获取借用或 cast | 编译失败 |
| const_borrowed any | 非 const try_borrow 无效；try_borrow_const 有效 |
| const any | try_borrow 返回 const_instance |
| const_value_ref | try_borrow 返回 const_instance；无 set |
| 仅支持只读借用的 value_ref | borrowable false；const_borrowable true；try_borrow 不降级 |
| Property 借用转发 | 与 bind 后的 value_ref 权限一致 |
| getter 按值 | 临时值保活，修改不直接影响宿主 |
| setter 校验 | 不被默认 mutable borrow 绕过 |
| getter 引用 | 只读借用；策略决定是否可直接修改 |
| 只写属性 | get 失败，set 可成功 |
| vector<bool> | 读写 bool，不能借用元素地址 |
| 越界 | get/set 返回错误 |
| 嵌套 getter/setter | 从内到外写回，错误传播 |
| modify callback 失败 | 直接路径允许部分修改；副本路径不调用 setter |
| 两个 registry | 返回值保留正确上下文，禁止意外跨表绑定 |
| Capability View | 不承担所有权，行为与原协议一致 |

建议使用 ASan/UBSan、异常注入、析构计数器及编译期 requires/static_assert 测试。禁止通过实际解引用悬空指针来验证失效规则。

## 13. 待确认决策

- 本文采用 access_mode；迁移前须核对旧 basic_instance 及所有 View 的布尔参数语义。
- any 采用 move-only、显式 clone、借用传播当前权限、显式只读降级；make/generate 返回 result 是本版建议，需对齐项目异常策略。
- SBO 32 字节仅为候选，不是 ABI 承诺；先完成 heap 路径。
- value_ref 采用有限 locator，V1 不支持任意拥有型代理上下文、非 const getter 或消费式 setter。
- property 默认 get 不暴露 mutable borrow；直接成员可通过显式借用修改。
- 未读取完整 GitHub 源码，尚未编译验证；具体 factory、registry 保活、错误类型、属性注册语法及容器 API 需要在实施前审查。

最终原则：instance 表达对象地址，any 表达值及其所有权，value_ref 表达逻辑位置及访问行为。三者不相互替代；所有权、可变性与写回策略分别建模。
