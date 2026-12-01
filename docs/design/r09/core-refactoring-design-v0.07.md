---
document_id: core-refactoring
title: Gneiss Base / Core — 核心修改设计与实现规划 v0.07
version: '0.07'
status: draft
kind: refactoring
updated: '2026-11-28'
supersedes: '0.06'
dependencies:
- core-base
- project-development-guidelines
- memory
- container
related:
- meta-refactoring
legacy_filename: core-refactoring-design-v0.02.md
---


# Base / Core — R04–R09 现行修订

R04-01：basic_handle<Tag, UInt=uint64_t>，无符号非 bool 整数，零空，from_value/value/empty/显式 bool/比较/hash；非拥有运行时定位，不保证有效性，不持久化，不内置 index/generation 或 manager 身份。跨 owner 使用违反契约。Slot Map/Allocator 延后。
R04-02/03：直接使用 std::unique_ptr/shared_ptr/weak_ptr，不要求通用 ref 包装；普通 T*/T&/span/string_view 借用，不保活、不检测悬空，不自动线程同步。R06-03 storage_ops 由 Core 生成，Meta 引用；无异常 relocate 为构造+析构，非任意 memcpy；无通用 runtime move construct。Owned Object 独立 delete/base adjustment。

R05-06/07/08：Core Value 独立于 Meta/Serialization；不可变共享 payload、可赋值、无可变子引用；builder 发布，path-copy 不保证 O(log N)。Kinds: null,bool,int64,uint64,float32,float64,guid,string,binary,record,sequence,map,tagged。GUID 16 字节逻辑值，nil 普通值合法；Map key 增加 GUID。StringName 持久化字符串。无独立数学 kind；packed sequence 仅内部优化，逻辑相等/hash/diff 一致，未要求首版实现；sequence at 返回 value。空 sequence 保留 positional/identified 模式。Tagged 使用 global_tag{guid id} 或 scoped_tag{guid domain,uint32_t id}，GUID 非 nil，局部 ID 可零；严格身份，未知 tag 合法，content 可 Null/嵌套。相同 tag 递归 diff，不同 tag 整体 replace；path 匹配完整 tag，不切换分支。

R06-07A：Record 字段键由整数 property_id 改为稳定名称（拥有型字符串），持久化字符串而非驻留编号。Record 仍有类型 GUID，字段名称唯一，排序/相等/hash 按一致的字符串语义，不能依赖进程驻留顺序作为稳定编码。property_step、record_insert/remove、diff、builder 等统一名称键；Map 与 Record 仍不同。逻辑名称修改须迁移字段及持久化路径。旧整数 ID 设计被替代；具体排序比较器与编码待实现确认。

附录保留旧设计用于追溯；冲突处以本节为准。未编译或验证性能。

## R07/R08 现行修订（已确认）

### Erased Storage（R08-05，替代 D04 多策略模板）

```cpp
struct storage_ops {
    size_t size, alignment;
    void (*destroy)(void*) noexcept;
    void (*copy_construct)(void*, const void*);
    void (*relocate)(void*, void*) noexcept;
};
template<size_t InlineSize = 32> class erased_storage {
public:
    erased_storage() noexcept = default;
    erased_storage(erased_storage&&) noexcept;
    erased_storage& operator=(erased_storage&&) noexcept;
    erased_storage(const erased_storage&) = delete;
    erased_storage& operator=(const erased_storage&) = delete;
    ~erased_storage() noexcept;
    bool empty() const noexcept;
    void* data() noexcept;
    const void* data() const noexcept;
    const storage_ops* ops() const noexcept;
    template<class T, class... Args> T& emplace(memory_tag tag, Args&&...);
    template<class F> error construct(const storage_ops&, memory_tag tag, F&&);
    result<erased_storage> clone(memory_tag tag) const;
    void reset() noexcept;
    void swap(erased_storage&) noexcept;
};
```

移除 CopyMode/HeapMode/InlineAlignment；固定 max_align_t 内联对齐，允许正确对齐的堆分配。SBO 要求尺寸、对齐及 noexcept relocation；destroy 必须 noexcept，copy_construct/relocate 可空。relocate 在非重叠未初始化目标构造并结束源寿命，不使用任意 memcpy。无 runtime move_construct、assign、hash/equality 等原生值操作。Core 可直接堆构造不可移动对象，Any 同样允许不可移动对象；Metadata/Binding 不强制移动，Locator 创建时要求可复制。Value Ref 复制使用 clone，失败传播规则待实现。Traits 仅禁用不可靠操作（特别是标准容器复制 traits 假阳性）。

空 Storage 首次直接构造；替换已有值先构造候选，成功 noexcept 提交，失败保持旧存储（不回滚外部副作用或别名参数修改）。construct 回调成功目标活，失败/异常目标未构造。移动源清空；SBO 搬迁可能使借用失效，堆指针转移不搬迁实际对象，但上层不承诺旧借用有效。is_inline/is_heap 可作调试，不作为业务核心 API。32 B 暂定，比较 16/24/32 B；不承诺 ABI/实时安全。Native Descriptor 独立 size/alignment，storage 可空，Core 不依赖 Meta。

### Core Value 与 Path（R07-07A/10/12、R08-07）

不新增 Set/Reference/Optional Kind。默认 Set 由 Serialization 表达为 Map Key + Null，复用 map_insert/remove；Identity Reference 表达 GUID（nil 仍为 GUID）；Optional None 为 Null，Some 透明，默认拒绝内部可能编码 Null 的契约。上述为 Serialization 策略，不是 Core Value 自动推断规则。Variant 与 Owned Object 保留 Tagged；Core 不识别分支业务类型。Map Key 仍限定 bool/int64/uint64/string/guid，排序与严格相等一致。Core Path 保留 property/index/identity/key/tagged，Meta Path 独立，仅复用基础 Step；无 optional_step 或 native type_id。旧 Some Tag 要求废弃。

### Identified Sequence 与 Owned Object（R07-05A/08）

identified_sequence<T> 为可选 Core 包装器候选，保存 GUID+T，逻辑暴露 T；非 nil 唯一，插入显式身份，重排保持身份，无自动 sidecar 或通用 set_identity。具体 API 与防止嵌入身份被可写借用修改待实现。owned_object<Base> 继续独占、move-only、堆实际对象地址稳定，移动 Owner 不移动 Derived；无通用 clone/adopt/release。普通默认持久化派生对象要求默认构造，特殊工厂显式；Core 不依赖 Registry 或 Serialization。

### 验收

测试高对齐/大对象/抛异常移动/不可移动堆构造、复制禁用、候选替换失败、析构计数、SBO 搬迁、跨平台布局；Core Value 的 Set Map Patch、GUID nil 与 Null 区分、Tagged 分支路径。未编译或测量；实施顺序见 refactoring-roadmap。

## R08M 内存与容器集成（现行补充）

依赖 memory、container 的现行契约。Base 提供通用容器、string/name、统一 Resource Allocator；Core 提供专用 Resource、byte_buffer、identified_sequence、slot_map。Record 字段、Core Property Step 和字符串 Map Key 均拥有字符串，不隐式 Intern 未知输入。Core Value payload、内部拥有数据及共享控制块使用长期普通堆；builder 临时内存不得逃逸。共享 payload 使用 allocate_shared 配合长期 Tagged Resource，不承诺递归传播到任意业务对象。

Erased Storage 仍只有 InlineSize 模板参数，按操作传 Tag，不保存 Resource/Tag：

```cpp
template<class T, class... Args> T& emplace(memory_tag tag, Args&&...);
template<class F> error construct(const storage_ops&, memory_tag tag, F&&);
result<erased_storage> clone(memory_tag tag) const;
```

上述签名与前述现行 API 一致；其余 SBO、候选替换、异常契约不变。Heap 统一 memory::allocate/deallocate，Move/Swap/Reset 不需 Tag。owned_object 使用 memory::create/destroy 实际类型 thunk，保留双指针布局目标。runtime_type_of 与 string_name 使用独立用途 Tag，Memory Tag/Tracking 不反向依赖两者。Slot Map/Allocator 延后旧说明由本节及 container 取代。布局未测量。


## R09 实施约束

Base 内部依赖从 Raw Backend 到 Tag/Tracking、Resource/Allocator、普通容器、名称池/类型池单向增长；诊断表使用原始 Backend。Storage、Native、Owned Object Ops 分离。Any 不再限制原生移动能力；Storage 无异常移动仅转移所有权或执行无异常 relocation。Owned Object 移动保持实际对象地址。

Core Value 发布后不可通过旧 builder 可写借用修改；所有内部拥有数据与控制块必须独立于临时 Resource。Patch 批次完整成功才发布，失败不改变输入；Inverse 仅针对对应结果。32 B SBO 为默认候选，不固定 ABI；共享 Payload 可并发读，独立 Handle 修改需同步。测试见 roadmap。



## 历史基线附录（仅供追溯，禁止作为实施契约）
# Gneiss Base / Core — 核心修改设计与实现规划 v0.03

状态：设计汇总，非已实现代码。
来源：core-erased-storage-design-v0.01.md（完整保留其设计正文）；当前会话提供的 type_id 与 compiler_type_name 实现及评审。
范围：Base 类型身份、Core 擦除存储、Owned Object、Value、数值转换、路径与 Patch/Diff。D06–D08 内容从历史 Meta 基线迁入，保留原章节号以便追溯；数学 Kind 与性能仍待评审。

# 第一部分：Core Erased Storage（D04）


状态：D04 已确认的目标设计；尚未实现或编译验证。
依赖：Core error/result（已存在）。关联：meta-value-access-design-v0.01.md、meta-value-ref-protocol-design-v0.01.md。

## 1. 职责与边界

独立 RAII 组件，拥有一个类型擦除的 C++ 对象，统一 SBO、对齐堆分配、构造、复制、重定位及析构。不负责借用、权限、类型身份、Registry、Capability 或 Value 转换。Core 不依赖 Meta。Metadata 共享只读 Payload 不迁移。

## 2. 操作表与策略

```cpp
struct storage_ops {
    std::size_t size, alignment;
    void (*destroy)(void*) noexcept;
    void (*copy_construct)(void*, const void*);
    void (*relocate_nothrow)(void*, void*) noexcept;
};
enum class storage_copy_mode { move_only, copyable };
enum class storage_heap_mode { disabled, enabled };
template<class T> struct storage_traits;
template<class T> const storage_ops& storage_ops_of() noexcept;
```

静态操作表由模板生成，可选操作不支持时为空。destroy 必须存在且无异常；relocate 在未初始化目标构造并结束源寿命。storage_traits 默认使用标准复制构造、无异常移动构造和析构 traits；允许禁用误判的操作，不允许强制启用不满足约束的操作，不提供自定义重定位。重点测试 vector<unique_ptr<T>> 等复制 traits 假阳性，Meta 原生操作表也须一致采用禁用规则。

## 3. API 草案

```cpp
template<std::size_t InlineSize = 32,
         std::size_t InlineAlignment = alignof(std::max_align_t),
         storage_copy_mode CopyMode = storage_copy_mode::move_only,
         storage_heap_mode HeapMode = storage_heap_mode::enabled>
class erased_storage {
public:
    erased_storage() noexcept;
    ~erased_storage() noexcept;
    // C++20 requires 按 CopyMode 启用或删除复制构造与赋值。
    erased_storage(erased_storage&&) noexcept;
    erased_storage& operator=(erased_storage&&) noexcept;
    template<class T, class... Args> T& emplace(Args&&...);
    template<class F> error construct(const storage_ops&, F&&);
    result<erased_storage> clone() const;
    bool empty() const noexcept;
    bool is_inline() const noexcept;
    bool is_heap() const noexcept;
    const storage_ops* ops() const noexcept;
    void* data() noexcept;
    const void* data() const noexcept;
    void reset() noexcept;
    void swap(erased_storage&) noexcept;
};
```

emplace 需约束完整非 cv 非数组对象、可构造、无异常析构，以及策略要求；运行时 construct 检查操作表与策略，不符合返回 Core error。具体错误枚举沿用现有 Core，待源码核实。原生异常与分配异常传播，不要求启用异常才能使用组件。

## 4. 布局与生命周期

持有借用的 const storage_ops*、empty/inline/heap 状态及 union（对齐内联字节缓冲区或堆指针）。操作表及其代码必须覆盖对象寿命；不允许短寿命局部表。空态 data/ops 返回空。SBO 要求 size、alignment 可容纳且 relocate_nothrow 存在；否则允许 Heap 时对齐分配，否则拒绝。不可移动对象直接在堆构造。分配与释放方式必须匹配。32 字节仅初始容量，实际 ABI 待测。

## 5. 构造、复制、替换

私有 construct_empty 负责分配、调用构造回调、成功后发布状态；回调成功时目标已构造，错误或异常时未构造。失败释放原始分配，不析构未构造对象。emplace 复用此机制；运行时回调可直接 placement new 或调用外部 read_construct。

空对象直接构造；非空对象先构造候选 storage，成功后 noexcept 移动替换。失败保留原对象，不保证回调主动修改的外部状态。emplace 返回最终存储内的 T&，不能返回候选缓冲区地址。copyable 模式构造时必须保证 copy_construct 存在；复制赋值先复制候选再替换，clone 与复制构造共享底层逻辑。move_only 删除隐式复制但保留 clone；不支持复制时返回错误。空 clone 的具体行为待与 Core result 约定核实。移动源为空，堆转移指针，内联重定位；自移动安全；swap 可用三次移动实现。无需公开未初始化内存提交接口。

## 6. 集成与实施

Meta type_ops 组合 storage_ops，原有 size/alignment/copy_construct/destroy/relocate_nothrow 迁移至该成员，其他身份、赋值、默认构造、类别及能力不变。Any 使用 move_only + heap enabled；Locator 使用 copyable + heap enabled。建议文件 core/storage_ops.hpp、core/erased_storage.hpp。

## 7. 验收

- SBO/Heap 边界、超对齐、禁止 Heap、不可移动类型、move-only、traits 禁用。
- 构造/复制失败及异常清理、替换保留旧值、析构计数、移动源为空、自移动、swap。
- 编译期策略拒绝、运行时错误、操作表寿命、分配释放匹配。
- x64/ARM64/WASM32 的 sizeof/alignof 和分配次数；无异常构建兼容性。

尚未检查真实 Core error 枚举、编译器行为和 ABI；本文件为设计而非已实现代码。

# 第二部分：Base 原生类型身份（Type ID）

状态：基于用户提供的现有实现及本轮评审；以下修改为目标设计，尚未合入源码。

## 8. 职责与约束

`gneiss::type_id` 为 uint64_t 进程内键，0 无效；不得序列化，不代表布局兼容性。持久化类型身份由 Meta 的 Type GUID 提供。Base 不依赖 Core 或 Meta。集中注册表复制编译器名称，按完整字符串去重，单调分配整数 ID，不回收、不复用；不以名称 hash 作为身份。相同工具链、名称生成规则、ABI、ODR 定义的合法命名类型可跨模块合并。

匿名命名空间、局部类型、lambda 及包含这些类型的模板实例不属于全局身份保证范围，即使在同一模块内也可能名称碰撞。C++20 无可靠通用检测机制；调用者必须遵守约束，注册入口可提供有限诊断。不得把非零 ID 当作已注册或类型安全的证明。

## 9. 建议实现：类型名称提取

原实现 GCC/Clang 使用首个分号作为结束位置，可能截断包含分号的非类型模板参数文本。改用已知探针推导固定前后缀，验证实际签名后切片，不解析类型名内部语法。以下为待跨编译器验证的参考代码：

```cpp
namespace gneiss::detail {
namespace compiler_type_name_detail {
struct type_name_probe_7f3a {};

template<class T>
constexpr std::string_view raw_signature() noexcept {
#if defined(__clang__)
    return __PRETTY_FUNCTION__;
#elif defined(_MSC_VER)
    return __FUNCSIG__;
#elif defined(__GNUC__)
    return __PRETTY_FUNCTION__;
#else
#error Unsupported compiler
#endif
}

struct signature_layout { std::string_view prefix, suffix; };
constexpr signature_layout get_signature_layout() noexcept {
    constexpr auto s = raw_signature<type_name_probe_7f3a>();
#if defined(__clang__) || defined(__GNUC__)
    constexpr std::string_view marker = "T = ";
#else
    constexpr std::string_view marker = "raw_signature<";
#endif
    constexpr auto p = s.find(marker);
    static_assert(p != std::string_view::npos);
    constexpr auto begin = p + marker.size();
    constexpr std::string_view probe = "type_name_probe_7f3a";
    constexpr auto q = s.find(probe, begin);
    static_assert(q != std::string_view::npos);
    return {s.substr(0, begin), s.substr(q + probe.size())};
}
}

template<class T>
constexpr std::string_view compiler_type_name() noexcept {
    using namespace compiler_type_name_detail;
    constexpr auto layout = get_signature_layout();
    constexpr auto s = raw_signature<T>();
    static_assert(s.starts_with(layout.prefix));
    static_assert(s.ends_with(layout.suffix));
    static_assert(s.size() > layout.prefix.size() + layout.suffix.size());
    return s.substr(layout.prefix.size(),
        s.size() - layout.prefix.size() - layout.suffix.size());
}
}
```

该方案仍依赖编译器实现，不保证名称唯一。clang-cl 走 Clang 分支；MSVC 格式必须实际验证。

## 10. 建议实现：归一化缓存与集中注册

保留现有 type_id 值类型及导出函数签名。将 cv/ref 归一化放在缓存模板实例之前：

```cpp
namespace gneiss::detail {
template<class T>
[[nodiscard]] type_id runtime_type_of_impl() noexcept {
    constexpr auto name = compiler_type_name<T>();
    static const auto id = intern_runtime_type(name.data(), name.size());
    return id;
}
}
namespace gneiss {
template<class T>
[[nodiscard]] type_id runtime_type_of() noexcept {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::is_void_v<U>) return {};
    else return detail::runtime_type_of_impl<U>();
}
}
```

保留现有 `std::mutex` + `std::map<std::string, type_id, std::less<>>`，异构查找、完整名称比较、首次注册复制名称。空名、分配失败、ID 耗尽按现有 noexcept/terminate 策略处理。只插入不删除时 size()+1 分配成立（目标平台 size_t 不宽于 uint64_t）。热路径仅静态缓存检查与整数读取；不保证跨动态库共享模板缓存。

建议注册表存活至进程退出，避免静态析构顺序问题：

```cpp
identity_table& identities() {
    static auto* const table = new identity_table;
    return *table;
}
```

这是有意保留进程级内存的方案，尚待确认宿主关闭及泄漏检测策略。动态构建必须共享唯一 Base；静态构建必须保证最终只有一个注册表。禁止仍有缓存 ID 时重置或卸载 Base。Engine Instance 生命周期与 Base 身份生命周期分离。

## 11. 与 Core / Meta 的关系

- Base：type_id、runtime_type_of、compiler_type_name。
- Core：storage_ops、erased_storage；拟议 owned_object 可依赖 Base，不依赖 Meta。
- Meta：Registry、type_ops、反射描述及持久化 GUID。运行时 ID 非 constexpr；可将静态操作表与 ID 查询函数分开，具体布局待评审。
- Type ID 的有效期不等于 Native Ops 的有效期。模块卸载前必须确保没有仍依赖该模块操作表、对象析构器或反射记录的使用者。
- 布局检查可在 Meta 或模块加载阶段按需进行；size/alignment 相等不能证明 ABI 兼容，Base 不强制要求完整对象类型。

## 12. Type ID 验收计划

| 测试 | 预期 |
|---|---|
| cv/ref 归一化、别名 | 同一类型同 ID |
| 不同合法命名类型 | 不同 ID |
| void | 无效 ID |
| 包含分号的结构化 NTTP | 名称完整且不同类型不合并 |
| 数组、函数、嵌套模板、不完整类型 | 按支持范围验证名称提取 |
| 多线程首次注册 | 无重复分配、无数据竞争 |
| 多 TU、共享 DLL/SO | 合法同类型同 ID |
| 模块卸载重载 | Base 不重置，ID 不复用；旧 Ops 不可使用 |
| 匿名/局部类型 | 记录限制与反例，不承诺自动拒绝 |
| GCC、Clang、MSVC、clang-cl、Emscripten | 各工具链独立验证，不要求跨工具链 ID 一致 |

# 第三部分：Core Owned Object（R02-03/04/07）

状态：语义已确认，接口与布局为待验证草案。暂定名称 `owned_object<Base>`。仅用于开放多态、独占拥有、内联持久化的值；固定类型优先 T/optional，封闭多态使用 variant。无独立持久化身份，不参与引用解析。无需全局 object 基类、虚函数或 Registry；允许具体 Base。第一版独立堆存储，无 SBO、隐式复制、release、任意裸指针接管、自定义 deleter；Clone 与分配器按需评审。

```cpp
template<class Base> struct owned_object_ops {
    type_id (*dynamic_type)() noexcept;
    Base* (*as_base)(void*) noexcept;
    const Base* (*as_const_base)(const void*) noexcept;
    void (*destroy)(void*) noexcept;
};
template<class Base, class Derived>
    requires std::derived_from<Derived, Base>
inline constexpr owned_object_ops<Base> owned_object_ops_for{
    []() noexcept { return runtime_type_of<Derived>(); },
    [](void* p) noexcept -> Base* { return static_cast<Derived*>(p); },
    [](const void* p) noexcept -> const Base* { return static_cast<const Derived*>(p); },
    [](void* p) noexcept { delete static_cast<Derived*>(p); }
};
template<class Base> class owned_object {
    void* object_ = nullptr;
    const owned_object_ops<Base>* ops_ = nullptr;
public:
    owned_object() noexcept;
    ~owned_object() noexcept;
    owned_object(owned_object&&) noexcept;
    owned_object& operator=(owned_object&&) noexcept;
    owned_object(const owned_object&) = delete;
    owned_object& operator=(const owned_object&) = delete;
    template<class Derived, class... Args>
        requires std::derived_from<Derived, Base>
    Derived& emplace(Args&&...);
    Base* get() noexcept;
    const Base* get() const noexcept;
    Base* operator->() noexcept;
    const Base* operator->() const noexcept;
    Base& operator*() noexcept;
    const Base& operator*() const noexcept;
    explicit operator bool() const noexcept;
    type_id dynamic_type_id() const noexcept;
    void reset() noexcept;
    void swap(owned_object&) noexcept;
};
```

完整对象地址不是 Base 子对象地址；转换由编译器生成，支持合法的多重/虚继承。实际构造还须约束完整、非抽象、可构造及无异常析构类型。空态两个指针均空，空类型 ID 无效（整理时补充的建议）。emplace 先构造候选，成功后替换；失败保留旧 Owner，不回滚外部副作用。移动转移指针，源置空，目标对象地址不变；reset 按实际 Derived 销毁。空解引用为契约错误。Meta 通过受控适配获得完整地址与实际 ID，不公开任意地址/操作表组合。共享 Base 类型身份与必要擦除技术，不强制复用整个 erased_storage 或 Any。

64 位预计两个指针 16B，get 有一次间接调用；不含对象、分配器开销。模块卸载前销毁所有引用其 Ops/析构器的 Owner，ID 有效不代表代码有效。动态构造关系见 Meta 文档；不由 Core 管理。

验收：空态、移动/自移动、替换异常、不可移动 Derived、无虚析构 Base、多重/虚继承地址调整、const 权限、析构计数、模块卸载约束、x64/ARM64/WASM32 布局与分配成本。未编译验证。

# 第四部分：Core Value、数值转换与持久化编辑基础设施

## 9. Core Value 数据模型（D06）

### 9.1 职责与依赖

`gneiss::value` 是格式无关、强类型的通用 DOM；独立节点拥有数据，不依赖 Document、Registry、Meta 或领域模块。Any 表达原生对象，Instance 表达借用，Value Ref 表达原生逻辑位置，Value 表达数据。未来脚本动态值独立设计，不预先限制实现。普通 JSON 继续直接遍历 Meta，不强制经 Value Tree；Capture / Apply / Restore 使用 Value。

封闭 Kind、开放业务表达：未知业务 Record 或 Tagged 无需注册即可保存、比较、遍历。禁止自定义 Kind 注册及运行时强引用。Optional、Variant、资产和对象持久身份均由 Tagged 表达，不保留专用 Kind。

### 9.2 类型与存储

```cpp
enum class value_kind : uint8_t {
    null, boolean, int64, uint64, float32, float64, string, binary,
    record, sequence, map, tagged
};
```

正式实现分配显式稳定编号，不使用 variant index 作为持久编号；旧编号迁移待验证。私有 std::variant，kind() 由内部 alternative 映射，不重复存储 tag。不复用 erased_storage。基础数值内联；字符串、Binary 和结构节点使用共享只读 Payload（shared_ptr<const T>）。目标节点大小暂定 24–32 字节，实际 ABI、短字符串及 Binary 成本待测。逻辑 Kind 与物理布局分离。

```cpp
class value {
public:
    value() noexcept;
    value(const value&);
    value(value&&) noexcept;
    value& operator=(const value&);
    value& operator=(value&&) noexcept;
    // 支持的标量、Binary、结构类型构造入口
    value_kind kind() const noexcept;
    template<class T> bool is() const noexcept;
    template<class T> const T* try_get() const & noexcept;
    template<class T> const T* try_get() const && = delete;
    bool operator==(const value&) const;
private:
    storage_type storage_; // 内部定义
};
```

无隐式跨 Kind 转换，无公开 variant，无可写引用。Value 自身可赋值替换，Payload 深度不可变；复制共享大型 Payload，不采用 COW。深层修改复制目标祖先节点，未修改子树共享；vector 容器仍需复制该层元素，不承诺 O(log N)。并发读取须无同一 Value 对象的并发修改。移动后状态及 noexcept 实现需验证，不能暴露非法空 Payload。

### 9.3 结构节点与身份

```cpp
struct value_property { property_id id; value content; };
struct record_value_data { guid type; vector<value_property> properties; };
struct sequence_value_data { vector<value> elements; vector<guid> identities; };
struct value_map_entry { value key; value content; };
struct map_value_data { vector<value_map_entry> entries; };
struct value_tag { guid domain; uint32_t id; bool operator==(const value_tag&) const = default; };
struct tagged_value_data { value_tag tag; value content; };
```

以上为内部 Payload 示意，不公开可变数据。Record 保留 Type GUID、Property ID，不保存字段名称、类型、元数据或声明顺序。Sequence 保留顺序和可选稳定元素 GUID；移除 fixed/keyed，约束由 Schema 决定。身份全部存在或全部不存在，非 nil、唯一、数量匹配；空序列不保存身份模式。Map Key 仅允许 bool、int64、uint64、string；不允许浮点、Binary、复合及引用 Key。Record/Map 顺序无语义。

Tagged 使用 Domain GUID + 局部 uint32 ID，不引入 Tag Registry。未知标签可正常保存；上层解释及校验。Optional 使用预定义 domain 和 none/some（none 内容为 null），保留嵌套语义。Variant 使用稳定 Schema Domain GUID 和 Alternative ID，Binding Data 映射 native index / stable ID / serialization label；无稳定配置仍可运行时访问，但不能捕获持久 Variant。禁止以 index 或 label hash 自动充当稳定身份。资产引用、场景对象引用等由所属模块定义标签及内容（如资产 type/uri map、对象 UUID）；具体领域 schema 不在 Core 固化。GUID 仍作为结构身份类型，普通 GUID 数据经 Representation 表达为规范字符串；数学数据经 Representation 表达为 Sequence 等结构，按 Serialization 策略可选 Tagged。专用 GUID/数学 Kind 延迟至 D13 性能评估，并非永久禁止。

### 9.4 Equality、Hash、规范化

严格 Kind + 内容比较，不跨数值类型转换。浮点 NaN 统一相等，正负零相等，无 epsilon；无穷按符号比较。Binary 按字节内容比较。Record 比较 type、字段 ID 与内容；Sequence 比较顺序、内容及身份；Map 比较键值；Tagged 比较完整标签和内容。相同不可变 Payload 可快速判等。

发布时 Record 按 ID 排序，Map 按固定 Kind 编号再按 Key 内容确定性全序排序；拒绝重复。Sequence 不排序。提供 hash_value(const value&) 运行时 Hash，等值必等 Hash，NaN/零规范化与 Equality 一致；不承诺跨进程/平台/版本稳定，不缓存 Hash，不实现 stable_hash。比较规范不要求改写原始浮点位模式。

### 9.5 Builder 与校验

```cpp
class record_builder {
public:
    explicit record_builder(guid type);
    explicit record_builder(const record_value&);
    error insert(property_id, value);
    error set(property_id, value);
    error erase(property_id);
    result<record_value> build() &&;
};
class sequence_builder {
public:
    sequence_builder();
    explicit sequence_builder(const sequence_value&);
    error append(value);
    error append(guid, value);
    error insert(size_t, value);
    error insert(size_t, guid, value);
    error set(size_t, value);
    error erase(size_t);
    error move(size_t from, size_t to);
    result<sequence_value> build() &&;
};
class map_builder {
public:
    map_builder();
    explicit map_builder(const map_value&);
    error insert(value key, value content);
    error set(const value& key, value content);
    error erase(const value& key);
    result<map_value> build() &&;
};
```

独立可变容器，不暴露可写引用；insert 要求不存在，set 要求存在。Sequence 移动身份随元素，set 不改身份。消费式 build 校验、规范排序、发布不可变 Payload；成功后 Builder 为空，失败保留逻辑内容可重试。Tagged 直接通过受控构造入口创建，验证 domain。构造入口具体错误签名待实现确认。

Core 负责字段 ID 合法唯一、Map Key 合法唯一、Sequence 身份一致、Tag domain 合法、无非法空 Payload 或循环。Meta/Serialization 负责 Schema 匹配，领域模块负责业务约束。移除 validate_persistent_value 的旧 Kind 白名单；不取消外部输入深度、节点数、字符串长度等资源限制，也不保证所有格式均能编码全部 Kind。

### 9.6 统一持久化路径

```cpp
struct property_step { property_id id; };
struct index_step { size_t index; };
struct identity_step { guid identity; };
struct key_step { value key; };
struct tagged_step { value_tag tag; };
using value_path_step = std::variant<property_step, index_step, identity_step, key_step, tagged_step>;
using value_path = std::vector<value_path_step>;
using value_path_view = std::span<const value_path_step>;
result<value> read_path(const value&, value_path_view);
result<value> replace_path(const value&, value_path_view, value replacement);
```

Core 与 Meta 仅共享 Property、Index、Identity Step；各自独立路径类型和执行机制（见 D08）。空路径表示根；Tagged Step 验证完整标签；replace_path 仅替换存在位置，不插入、不删除、不切换标签，原树始终不变。递归定位并通过 Builder 自内向外替换祖先。结构修改由 Builder 支撑，D08 增加独立 Core Value Patch 与 Diff。Meta 仍按 D03 modify/Setter 写回，失败不保证回滚。并非所有运行时位置均可持久化；property_id 归属 Core，路径扩展见 D08；格式兼容性待验证。

### 9.7 迁移与文件组织

建议 Core 文件 value.hpp、value_kind.hpp、value_path.hpp、value_builder.hpp、detail/value_payload.hpp。先实现独立数据模型和测试，再迁移 Scalar/Representation 与 Serialization（D07）、路径（D08）及 Serialization Capture/Apply/Restore。旧 ref<meta::object> 移至 Any/Ref；旧 optional/variant/asset_reference/object_reference Kind 改为 Tagged；移除 fixed/keyed 与公开 payload。普通 JSON 不强制改格式；现有快照的版本迁移、稳定编号、标签分配及领域配置需显式确定，不能直接假定旧数据兼容。

### 9.8 验收与待验证

- Kind 编号、严格类型访问、右值 try_get 编译拒绝；Core 不依赖 Meta。
- x64/ARM64/WASM32 节点大小、对齐、字符串与 Binary 分配成本。
- 共享 Payload、复制隔离、移动状态、无可写引用逃逸。
- Builder 重复 ID/Key、非法 Key、身份一致性、失败后重试及规范排序。
- Equality/Hash 的 NaN、正负零、Binary、无序集合和未知 Tag。
- 嵌套 Optional、Variant 重排/重复原生类型、稳定标签、持久引用往返。
- Path 空路径、深层替换、标签不匹配、缺失位置、原树不变。
- Capture/Restore 往返、旧格式迁移及普通 JSON 回归。

D06 已确认；以上 API 为目标草案，未编译验证。D07 已确定原生类型映射与 Representation，D08 决定路径细节，D09 决定 Binding Data，D10 决定类型身份。具体编号、标签 GUID、旧格式迁移及性能测量仍待落实。

### 10.4 Core Numeric Conversion

```cpp
template<class To, class From> // 约束为受支持数值类型，不含 bool
result<To> numeric_cast(From source,
    numeric_conversion_policy policy = numeric_conversion_policy::lossless);
```

| 转换 | lossless | allow_precision_loss |
|---|---|---|
| 整数到整数 | 范围内 | 同左 |
| 整数到浮点 | 精确可表示 | 允许合法舍入 |
| 浮点到整数 | 有限、整数值、范围内 | 同左 |
| 浮点到浮点 | 精确可表示 | 允许合法舍入、下溢为零 |
| NaN/Infinity 到浮点 | 保持数值类别（Infinity 保持符号） | 同左 |

禁止溢出、回绕、负数转无符号、小数截断、NaN/Infinity 转整数、有限值溢出为 Infinity。浮点之间保留零符号；转整数可统一为零。NaN 不要求保留 payload 或 signaling/quiet 区别。Bool/String 不参与跨 Kind 转换；解析/格式化独立。错误分类建议 out_of_range、precision_loss、invalid_numeric_value，映射实际 Core Error 待核实。必须在危险 cast 前检查范围，不能依赖可能 UB 的反向 cast。标准整数可用 std::in_range（仅其支持类型）；long double、字符整数等支持边界待验证。暂不提供 truncate/round/saturate。

### 11.3 Sequence Identity（D08-03/04）

Identity 为当前 Sequence 内唯一非 nil GUID，与业务值、Asset ID 区分；全部有或全部无，空序列不保存模式，由 Schema 决定。Sequence Ops 增加可选 identity_at(const void*, size_t)->result<guid>、find_identity(const void*, const guid&)->result<size_t>，Facade/View 提供 identifiable、identity_at、find_identity。普通 vector 默认无身份；Traits 适配业务对象 ID 或专用容器。Identity Locator 保存 GUID，每次查找；Index Locator 保存位置，插入/排序后可能定位不同元素。Meta 不生成 GUID。

建议独立 Core identified_sequence<T>，拥有元素与身份，调用者提供 GUID；不采用通用外部 sidecar。API 草案：size/empty、at、identity_at/find_identity、emplace(index,id,args...)、erase(id)、move(id,index)、replace(id,value)、swap_elements、sort。新元素新 ID；修改/替换/移动/排序保留 ID；删除移除；同容器复制元素新 ID，整体复制保留 ID；反序列化、Undo 恢复及 Prefab 实例化保留原 ID。无 set_identity；普通新元素不复用已删除 ID。交换业务值不交换身份，结构交换/排序身份跟随元素。完整迭代器、异常安全、AoS/SoA、索引和分配策略待独立组件设计与 D13。

### 11.4 Core Value Patch（D08-05/06）

```cpp
struct replace_operation { value_path path; value data; };
struct record_insert_operation { value_path path; property_id property; value data; };
struct record_remove_operation { value_path path; property_id property; };
struct map_insert_operation { value_path path; value key; value data; };
struct map_remove_operation { value_path path; value key; };
using sequence_selector = std::variant<index_step, identity_step>;
struct sequence_begin {}; struct sequence_end {};
struct sequence_at { size_t index; };
struct sequence_before { guid anchor; }; struct sequence_after { guid anchor; };
using sequence_position = std::variant<sequence_begin, sequence_end, sequence_at, sequence_before, sequence_after>;
struct sequence_insert_operation { value_path path; sequence_position position; std::optional<guid> identity; value data; };
struct sequence_remove_operation { value_path path; sequence_selector element; };
struct sequence_move_operation { value_path path; sequence_selector element; sequence_position position; };
using value_patch_operation = std::variant<replace_operation, record_insert_operation,
    record_remove_operation, sequence_insert_operation, sequence_remove_operation,
    sequence_move_operation, map_insert_operation, map_remove_operation>;
class value_patch {
public:
    bool empty() const noexcept; size_t size() const noexcept;
    std::span<const value_patch_operation> operations() const noexcept;
    void append(value_patch_operation); void clear() noexcept;
private: std::vector<value_patch_operation> operations_;
};
result<value> apply_operation(const value&, const value_patch_operation&);
result<value> apply_patch(const value&, const value_patch&);
```

Replace 指向已有节点，空路径为根；其他操作指向父容器。Insert 要求不存在，Remove/Replace 要求存在，无 Upsert；Map rename 用 Remove+Insert。Move 在移除源后解析目标位置，自身为锚点非法。Core 支持 Index 和 Identity，不理解 Schema/Prefab。按顺序执行，批量全部成功才返回新树，原树不变；无外部事务。单操作供 Prefab 自行解释冲突。诊断至少包含失败操作 index、错误码，区分路径缺失、类型不符、重复、越界、身份/锚点缺失、非法操作；具体 result 错误载体待核实。

### 11.5 Undo 与 Diff（D08-07/08）

```cpp
struct reversible_patch_result { value data; value_patch inverse; };
result<reversible_patch_result> apply_reversible_patch(const value&, const value_patch&);
result<value_patch> diff(const value& before, const value& after);
```

逆向操作按每次执行前状态生成并反序排列；Replace 恢复旧值，Insert/Remove 互逆，删除恢复旧值及身份，Move 恢复原位置。Sequence 逆向使用原 Index，即使有身份；只保证针对正向结果恢复逻辑相等，不保证跨版本重放。普通 Apply 不强制生成 inverse。

（Editor 规则的权威归属见 Editor 文档。）Editor 默认保存 before/after 不可变快照，未修改 Payload 共享；祖先容器仍可能复制子节点数组。普通资产保存权威 Value，Prefab Instance 保存 Override Set 状态，不保存 Resolved Value 或运行时对象作为权威历史。Editor 管理历史、交互合并、内存预算、多资产编辑与同步。

Diff 确定性、相等为空、apply_patch(before,diff)==after，不要求最少操作。共享 Payload 快速跳过；不同 Kind、不同 Record Type GUID、不同 Tag 整体 Replace；标量/String/Binary 整体 Replace；同 Tag 递归；Record/Map 有序双指针比较，新增/删除/共有递归。有身份 Sequence 建索引、删除缺失元素、按目标顺序插入/移动、共有身份递归；无身份同长度按 Index 递归，否则整体 Replace；身份模式不同整体 Replace。暂不引入 LIS/LCS/Myers 或 Diff Options；Vector 移动可能 O(n²)。Core Diff 不理解 Override Boundary，不能从数据差异反推覆盖意图。

## 跨模块边界与验收
### 11.10 迁移、验收与未决

Core 建议 value_path.hpp、value_patch.hpp、value_diff.hpp，identified_sequence 独立组件；Meta property_path 与执行器、Sequence/Associative Locator；Serialization 路径解析；Scene/Prefab Override Set/Resolver；Editor 提交与历史。先 Core 测试，再 Meta 路径/身份，再 Serialization 映射，最后 Prefab/Editor 集成。原始基线文档不改写。

- 测试空路径、Getter 临时寿命、只读权限、嵌套 Setter 顺序/失败、Optional/Variant、原生 Key 比较及 Registry、Identity Locator 重排/删除/恢复、正式 Scalar Setter。
- 测试 Patch 八操作、空根、错误原子性、Move 移除后位置、自锚点、逆向往返、Diff 确定性和逻辑相等、空 Sequence 身份模式。
- 测试 Prefab 基础插入/删除/移动、锚点缺失、重复 ID、依赖失败不误操作同 ID Base、相同值覆盖、归并反例、Revert 依赖拒绝、冲突保留和状态索引。
- 测试 Representation/动态无身份边界、固定槽位、Optional/Variant Tag、Data-first/Native-first 失败、Setter 校正与额外捕获、预览重建及 Undo 恢复权威数据。
- D13 评估 Key 共享分配、身份索引及容器布局、路径递归、Patch 重复祖先复制、快照保留内存、Diff 大序列移动、完整 Resolution 成本。

API 均为未编译草案；错误载体、路径工厂签名、序列身份容器完整 API、Override ID 生成及归并后 ID 保留细则、依赖追踪实现、持久化格式迁移、编辑模式选择与 Schema 验证细节仍需实现验证。D08-17 为本章整合，不新增设计承诺。D09–D14 待讨论。

## 修订摘要
本次仅纳管元数据及明确边界：World Handle/对象身份索引归 scene-prefab；Base `gneiss::ref<T>` 是现有共享所有权设施，不等同 Object Ref 或待确认 Asset Ref。确定性 GUID 派生算法尚未确定，不增加 Core API。原技术正文保留，待评审项不升级为已确认。
