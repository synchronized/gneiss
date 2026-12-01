---
document_id: memory
title: Gneiss 内存与容器架构设计
version: '0.03'
status: draft
kind: architecture
supersedes: '0.02'
dependencies: []
related:
- core-base
- core-refactoring
- meta-refactoring
- serialization-refactoring
- async
- asset
- project
updated: '2026-11-28'
---

# Gneiss 内存与容器架构设计

## 1. 范围与状态

本文覆盖 R08M-01 至 R08M-09H。方案 B 自定义 Resource Allocator 已明确确认，替代 Runtime Tag 与双 Allocator 模型。生命周期及 String Name 已确认；Tracking、模块集成与容器选型细节作为设计默认方案，尚未实现验证。容器具体契约见 container 文档。

## 2. 架构原则

- 分配策略优先由拥有内存的模块决定；身份对象可使用静态 create 或领域工厂，普通值保留构造函数、栈和内联存储。RAII 使用标准智能指针及匹配的 deleter。
- 普通分配、用途标记、特殊生命周期、预算四者分离。控制外层对象分配不等于控制内部容器；不承诺任意业务类型递归传播 allocator。
- Base 提供字节级分配、Tag、标准容器适配及底层后端；Base 提供通用容器，Core 提供专用 Resource 和领域无关高级容器；Frame/Task/World 等领域决定回收时机。GPU 内存及 OS 映射独立管理。
- 普通堆支持任意顺序及跨线程释放；专用 Resource 不必具备这些能力。统一基础设施不意味着统一释放语义。

```text
领域 Frame / Task / World / Scratch
    -> Core arena_resource / fixed_pool / 标准 PMR Pool
    -> upstream memory_resource (可为 tagged_resource)
普通容器 -> allocator<T> -> memory_resource -> Base memory::allocate/deallocate
Base Memory -> 固定 Allocation Backend
```

## 3. Base Memory 契约（R08M-02、02A、03、06）

```cpp
namespace gneiss {
using memory_resource = std::pmr::memory_resource;
struct memory_tag {
    uint32_t value = 0;
    auto operator<=>(const memory_tag&) const = default;
};
namespace memory {
memory_resource* default_resource() noexcept;
memory_resource* resource(memory_tag tag);
void* allocate(size_t bytes, size_t alignment, memory_tag tag = {});
void deallocate(void* ptr) noexcept;
memory_tag register_tag(std::string_view name);
std::string_view tag_name(memory_tag tag);
template<class T, class... Args> T* create(memory_tag tag, Args&&... args);
template<class T> void destroy(T* object) noexcept;
}
}
```

普通入口只释放由该入口取得的原始地址，不接受 Arena 子分配或任意 new/malloc 指针。合法对齐为非零二次幂；成功满足大小和对齐，失败抛出 std::bad_alloc；错误释放、重复释放及非法参数属于契约违反。原生构造异常原样传播。零字节、空指针释放及最大容量细节需实现前明确（建议空指针释放 no-op）。不得用当前策略释放旧分配。后端必要元数据不能因关闭诊断而消失。

默认 Resource 为 Tag 0 的普通堆 Resource，非空、进程级稳定，经过 Base Memory；不修改标准库默认 Resource。resource(tag) 返回稳定驻留的 Tagged Resource，可能在首次创建时分配失败。显式 nullptr 非法；固定容量使用 null_memory_resource。Resource 非拥有；释放须匹配大小、对齐及等价 Resource。

后端第一版系统分配器，构建时选择（例如 GNEISS_MEMORY_BACKEND=system/mimalloc），不运行时切换，不公开虚拟 Backend 或 Allocator Manager。未来宿主注入接口按需设计。系统后端必须正确处理过度对齐及配对释放；不自研通用堆或线程缓存。mimalloc 等为可选候选，未选定依赖。默认不接管全局 new/delete（R08M-07 提案）。

### 3.1 类型化创建

create<T> 先 allocate(sizeof(T), alignof(T), tag)，再 construct_at；构造失败释放原始内存并重抛。destroy<T> 对空指针无操作，先 destroy_at 再 deallocate；要求实际类型和原始地址正确、析构不抛异常。不自动传播 allocator。私有构造/析构由类型工厂或明确友元处理。

可用 std::unique_ptr<T, memory_deleter<T>> 与 memory::make_unique<T> 便利设施；不建立自定义智能指针体系。deleter 不可随意用于派生到基类转换后的地址。共享对象用 std::allocate_shared 和适当 allocator，控制块直到最后 weak_ptr 释放才结束。PMR 的 new_object/delete_object 可用于专用分配，注意 new_object 使用 allocator-aware construction，与 construct_at 不等价。

## 4. Memory Tag（R08M-03）

开放 uint32_t ID，0 未分类；进程内统计用途，不持久化、不使用 GUID、不复用 runtime_type_of 或 string_name。相同名称返回同 ID，系统复制名称、登记线程安全、ID 不删除或复用。名称约定 module.category.subcategory，报告按前缀聚合，不建公开 Tag Tree。Tag 注册及 Tracking 内部存储走不被跟踪的底层路径，避免递归及初始化循环。ID 耗尽、非法 ID、名称视图稳定性及静态销毁顺序需明确。

```cpp
memory_tag mesh_tag() {
    static const auto tag = memory::register_tag("render.mesh");
    return tag;
}
```

Tag 不选择分配算法。实际分配记录保留原始 Tag；移动或交换容器不自动重新分类。未来分配使用目标 allocator 的 Tag。这是分配来源统计，不是当前业务所有者统计。

## 5. 统一 Resource Allocator（R08M-09A.1，方案 B）

默认容器使用自定义 STL Allocator，保存一个非拥有 PMR Resource 指针。独立默认 Resource 是自研适配层的主要理由；不宣称比标准 PMR 更快。保留容器 Allocator 模板参数。无状态 heap_allocator 仅为未来优化，不引入 tagged_allocator。

```cpp
template<class T> class allocator {
public:
    using value_type = T;
    using is_always_equal = std::false_type;
    using propagate_on_container_copy_assignment = std::false_type;
    using propagate_on_container_move_assignment = std::false_type;
    using propagate_on_container_swap = std::false_type;
    allocator() noexcept : resource_(memory::default_resource()) {}
    explicit allocator(memory_resource* r) noexcept : resource_(r) { assert(r); }
    template<class U> allocator(const allocator<U>& a) noexcept : resource_(a.resource()) {}
    T* allocate(size_t n) {
        if (n > SIZE_MAX / sizeof(T)) throw std::bad_array_new_length{};
        return static_cast<T*>(resource_->allocate(n * sizeof(T), alignof(T)));
    }
    void deallocate(T* p, size_t n) noexcept {
        resource_->deallocate(p, n * sizeof(T), alignof(T));
    }
    memory_resource* resource() const noexcept { return resource_; }
    allocator select_on_container_copy_construction() const noexcept { return {}; }
    template<class U> bool operator==(const allocator<U>& a) const noexcept {
        return *resource_ == *a.resource();
    }
    template<class U, class... Args> void construct(U* p, Args&&... args) {
        std::uninitialized_construct_using_allocator(p, *this, std::forward<Args>(args)...);
    }
private:
    memory_resource* resource_;
};
```

草案需验证 rebind、零长度、节点及 pair 构造。Resource 指针构造为 explicit，因此容器显式传 `allocator<T>{resource}`，不依赖隐式指针转换。普通复制构造使用 Gneiss 默认 Resource；移动构造继承源；指定 Allocator 构造使用指定目标；赋值保留目标；swap 不传播且要求等价，否则标准容器行为未定义。Allocator 自身复制与 rebind 保留指针。支持 Uses Allocator Construction（含 pair），不要求普通业务类型参与；嵌套元素赋值仍遵循自身契约。不同 Resource 移动可能分配、抛异常。

## 6. Resource 与生命周期（R08M-09A.2）

Tagged Resource 保存 Tag，转发统一普通堆；同一 Tag 返回同一进程级 Resource。兼容普通 Tagged Resource（含默认）双向等价，原始分配记录决定释放统计；不等价于任意外部 Resource。Arena/Pool 按实例身份，不能因上游相同或 deallocate no-op 声称等价。等价须同时保证释放兼容与无独立回收依赖。外部 Resource 遵循其自身契约。

Resource、Allocation、Object 三种寿命独立；Allocator 不保活、不保存 token。Resource 必须覆盖所有使用与释放（含 weak 控制块）。复制到默认堆或显式 allocator-extended 构造只迁移容器及正确参与构造协议的元素，不消除 span、指针、shared_ptr 或普通业务对象内部依赖。不引入通用 clone/migrate/promote。移动及 NRVO 不迁移 Resource；短字符串 SSO 也不解除 Resource 依赖。

Arena reset/rewind 前销毁所有依赖被回收存储的容器；clear 不释放 capacity。Frame Context 先销毁 optional<frame_data>，等待相关 CPU/GPU 使用完成后回收，再重建数据；成员 Resource 先构造后销毁。Task Arena 可在正确同步且无并发、无线程亲和限制时迁移线程；TLS Scratch 不跨挂起。普通堆支持跨线程释放，专用 Resource 默认不保证同步。Debug epoch、ASan 辅助，不承诺检测全部逃逸。

## 7. Arena / Linear / Stack（R08M-05）

三种基础设施：linear_block、arena_resource、arena_scope。Linear 为非拥有单块游标，Arena 为多块增长，Stack/Scratch 通过 Marker 回退实现；Frame/Task 由领域 Context 管理，不重复实现分配算法。

```cpp
class linear_block {
public:
    explicit linear_block(std::span<std::byte> memory) noexcept;
    linear_block(const linear_block&) = delete;
    linear_block& operator=(const linear_block&) = delete;
    void* try_allocate(size_t bytes, size_t alignment) noexcept;
    size_t mark() const noexcept;
    void rewind(size_t offset) noexcept;
    void reset() noexcept;
    size_t capacity() const noexcept;
    size_t used() const noexcept;
    size_t remaining() const noexcept;
private:
    std::span<std::byte> memory_;
    size_t offset_ = 0;
};
class arena_resource final : public memory_resource {
public:
    explicit arena_resource(memory_resource* upstream = memory::default_resource());
    arena_resource(std::span<std::byte> initial, memory_resource* upstream);
    ~arena_resource() override;
    arena_resource(const arena_resource&) = delete;
    arena_resource& operator=(const arena_resource&) = delete;
    arena_resource(arena_resource&&) = delete;
    arena_resource& operator=(arena_resource&&) = delete;
    arena_marker mark() const noexcept;
    void rewind(arena_marker) noexcept;
    void reset() noexcept;
    void release() noexcept;
protected:
    void* do_allocate(size_t bytes, size_t alignment) override;
    void do_deallocate(void*, size_t, size_t) noexcept override;
    bool do_is_equal(const memory_resource&) const noexcept override;
};
```

linear_block 容量不足返回 nullptr（正常状态，不是系统 OOM），对齐须基于实际地址而非仅 offset，检查溢出。Arena 分配失败抛异常；多 Block 增长不移动已有对象，增长倍率内部决定，超大请求可单独分块。deallocate no-op，不添加 Free List；容器仍须析构，频繁扩容会保留旧 Buffer，建议 reserve。Arena 不自动析构对象、不维护 destructor list。

| 操作 | 回收范围 | 上游块 |
|---|---|---|
| rewind | Marker 之后 | 默认保留 |
| reset | 全部逻辑分配 | 保留 |
| release / 析构 | 全部 | 归还拥有块，不释放外部初始 Buffer |

Marker 不透明，表达 Block + Offset；仅限所属 Arena 的仍有效位置，reset/release 失效，回退后不可向前恢复。Debug 可记录身份/Epoch，但不承诺检测所有旧 Marker 重用。回收前必须结束相关对象生命周期及后续释放需求。外部初始 Buffer 必须存活；std::pmr::null_memory_resource() 作为 upstream 表达固定容量（不足抛 bad_alloc）。Arena 不复制、不移动、默认不线程安全。

```cpp
void import_mesh(arena_resource& scratch) {
    arena_scope scope{scratch}; // 记录 marker，析构 rewind
    std::pmr::vector<vertex> vertices{&scratch};
    // 使用 vertices，先析构容器，再析构 scope
}
```

arena_scope 不复制移动，严格 LIFO 嵌套；存活期间不得任意 reset/release 或破坏 marker。不能让外部长期容器在 scope 中扩容后继续持有被回退的内存。Thread-local Scratch Scope 禁止跨协程挂起点；Task Arena 可跨挂起，但任务拥有其生命周期、地址稳定且无并发访问。Frame Arena 等待所有 CPU 使用者及相关 GPU 完成信号后才重置，可多帧轮换。线程缓存交给成熟堆后端，不等同于线程局部 Arena。

## 8. Pool（R08M-06）

Multi-size Pool 优先 std::pmr::unsynchronized_pool_resource / synchronized_pool_resource，不自研通用多尺寸分配器。Fixed Pool 有明确需求时实现，原始内存设施，不强制继承 PMR。

```cpp
class fixed_pool {
public:
    fixed_pool(size_t slot_size, size_t slot_alignment, memory_resource* upstream);
    ~fixed_pool();
    fixed_pool(const fixed_pool&) = delete;
    fixed_pool& operator=(const fixed_pool&) = delete;
    fixed_pool(fixed_pool&&) = delete;
    fixed_pool& operator=(fixed_pool&&) = delete;
    void* allocate();
    void deallocate(void*) noexcept;
    size_t slot_size() const noexcept;
    size_t slot_alignment() const noexcept;
    size_t capacity() const noexcept;
    size_t live_count() const noexcept;
    void release() noexcept;
};
```

空闲 Slot 内存保存 free_node::next；Slot 大小及对齐至少满足 free_node，stride 对齐。allocate 弹出空闲节点，耗尽时增长；deallocate 在已结束业务对象生命周期的 Slot 中构造 free_node 并入链。非增长路径 O(1)。初始延迟分配，多 Block 保持存活地址稳定，默认保留高水位，不自动 trim。release 及析构要求所有 Slot 已归还；错误指针及重复释放为契约违反，诊断按需。默认无内部同步。对象构造失败必须归还 Slot；对象析构由调用者负责。Object Pool 工厂与拥有型对象存储语义不同，暂不引入必需类型。Slot Map 负责 Handle/Generation，ECS Chunk 负责组件布局，均可按需使用 Pool，不由 Pool 提供身份或遍历。

## 9. Tracking 与预算（R08M-07，设计默认）

公共类型布局不随 Tracking 开关改变。诊断等级候选 Off / Basic / Full，Trace 为后续调用栈或事件扩展。构建时选择，不任意切换现有记录机制；运行时可控制报告。Backend Metadata 与 Tracking Metadata 分离。Header 便于直接读取原始大小/Tag/地址，Table 便于枚举泄漏但有查表及同步开销；不锁定具体实现。关闭 Tracking 仍须正确释放，不能省略必要的地址/对齐信息。Tracking 自身不递归跟踪；记录失败时的清理与统计一致性待设计。

```cpp
struct allocation_stats {
    uint64_t live_bytes, peak_bytes, live_allocations;
    uint64_t total_allocations, total_deallocations;
};
allocation_stats stats() noexcept;
allocation_stats stats(memory_tag tag) noexcept;
struct allocation_record {
    const void* address;
    size_t size, alignment;
    memory_tag tag;
    uint64_t allocation_id;
};
```

多原子计数器查询可为近似快照，不承诺全局一致时刻。Off 模式查询如何表达不可用、Full 记录枚举 API 尚未确定。显式 allocate 可增加默认 std::source_location::current() 参数；STL allocator 内部只能自然捕获适配层位置，不保证业务调用点。不要求每个 allocator 保存位置，不默认捕获调用栈。默认不替换全局 new/delete，可选应用级集成；普通 STL、malloc、GPU、第三方分配并不保证被覆盖。

Base 统计上游申请字节，Arena/Pool 单独报告 reserved_bytes、used_bytes、peak_used_bytes、适用时 live_count。Arena 上游 16 MiB、内部使用 6 MiB 不得汇总为 22 MiB。外部 Buffer 与上游拥有容量应区分；内部 used 是否含对齐浪费待实现明确。统计不等同 RSS。Budget 属于 Asset/Render/World 等领域，决定淘汰、降级或延迟；Tag 不绑定硬预算，固定容量或 Budget Resource 按需实现。

## 10. 核心模块集成（R08M-08，设计默认）

| 设施 | 策略 |
|---|---|
| runtime_type_of / string_name | 独立用途 Tag；Tag/Tracking 内部走原始 Backend，避免初始化循环 |
| erased_storage | 普通堆；emplace/construct/clone 按操作传 Tag，不保存 Tag/Resource |
| Any / Locator | meta.any / meta.locator；Map Key 使用长期普通 Resource 的 allocate_shared |
| owned_object | memory::create/destroy 实际类型 thunk，保留双指针布局 |
| Registry | Builder/Frozen 第一版普通 Tagged Resource，Arena 优化延期 |
| Core Value | 不可变 payload 及内部拥有数据使用长期普通堆；临时 builder 不泄漏 Arena |
| Serialization | Plan 长期普通 Resource；同步解析 Scratch/Arena；结果不依赖 Scratch |
| Coroutine Frame | 普通堆，跨线程释放；promise new/delete 对齐及编译器契约待验证 |

Any/Owned Object 拥有原生对象，不拥有其外部 Resource。无需修改 Native Ops 或引入通用 Construction Context。Tag 候选 base.type_id、base.string_name、core.erased_storage、core.owned_object、core.value、meta.registry、meta.metadata、meta.binding、meta.any、meta.locator、meta.map_key、serialization.plan、serialization.scratch、async.coroutine_frame、async.task；不要求递归用途归类。

## 11. 实施范围与验收

| 优先级 | 内容 |
|---|---|
| P0 | Base allocation/deallocation、Tag、STL allocator、tagged_resource、系统 Backend |
| P1 | linear_block、arena_resource、arena_scope、标准 PMR Pool 使用验证 |
| P2 | 按需 fixed_pool、可选 mimalloc、特殊容器选型 |
| P3 | 按需 Object Pool、额外诊断及专用优化 |

验证清单（整理时补充，尚未执行）：合法对齐及过度对齐、整数溢出、构造失败清理、跨线程释放、不同 Tag 容器复制移动 swap、标准 allocator rebind、Arena 多块地址稳定、外部 Buffer、固定容量失败、Marker 嵌套及回收前析构、Pool 增长及 Slot 重用、Tracking 无递归和无重复统计。目标平台 Windows/Linux/macOS/Android/iOS/Emscripten，验证 C++20 PMR API、异常配置、WASM32、线程模式及 DLL 边界。禁用异常构建不承诺可恢复 OOM。布局与性能以实际 Benchmark 为准。

## 12. 决策与替代关系

| 决策 ID | 状态 | 内容及替代关系 |
|---|---|---|
| R08M-01 | 已确认，部分替代 | PMR 标准协议保留；普通 allocator 最终由 09A.1 替代 |
| R08M-02 | 已确认，部分替代 | 非空 Resource、稳定默认、异常及等价契约保留；不再是唯一普通入口 |
| R08M-02A | 已确认 | 模块控制、普通值语义、取消全面 PMR 传播要求 |
| R08M-03 | 已确认方向 | 字节入口、开放 Tag、类型化创建、普通释放只传指针 |
| R08M-04 | 已确认方向 | 建立混合容器层，不全面重写 STL |
| R08M-04A | 部分被替代 | Runtime Tag allocator 被 09A.1 取代；保留 STL 与模板参数 |
| R08M-04A 补充 | 已确认 | 普通与专用释放分离、显式生命周期迁移、保留 allocator 模板参数 |
| R08M-05 | 已确认 | Linear/Arena/Stack 收敛为三设施 |
| R08M-06 | 已确认 | 系统 Backend、构建时选择、PMR Pool、Fixed Pool 按需 |
| R08M-07 | 部分被替代 | 双 allocator 废弃；Tracking 与预算分离为设计默认 |
| R08M-08 | 设计默认 | 模块内存集成 |
| R08M-09A.1 | 已确认 | 方案 B，自定义 Resource Allocator |
| R08M-09A.2 | 已确认 | 非拥有 Resource、显式迁移与回收约束 |
| R08M-09B–H | 已确认方向 / 设计默认 | 详见 container |


v0.03：R09 审查，清理重复状态，补充初始化与异常约束。v0.01：首次整理。保留早期方案的理由及替代关系；不把待确认提案当成实施契约。

## R09 实施约束

Raw Backend → Tag/Tracking → Resource/Allocator → 普通容器 → 名称/类型池为依赖顺序；底层内部表不得递归经过 Tracking。必需分配记录插入失败时回收原始分配并报告失败；纯诊断事件允许丢失。Arena rewind 前须结束所有受影响对象及容器存储的使用，即使容器在 marker 之前构造但之后扩容。Basic 统计需原始 size/tag，快照可近似。
