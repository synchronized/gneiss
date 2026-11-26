# Gneiss Meta Registry 设计 v0.01

状态：D01 讨论完成，待实现验证。基线：meta-core-design.md（commit 1bf61bd7）。本文是目标架构，不是现有实现说明。C++20。

## 1. 生命周期与公共 API

构建与发布分离；支持多个独立 Registry，无默认全局 Registry。原生反射不依赖 Registry。Builder 独占修改权限，冻结后共享只读所有权。

```cpp
class registry;
using registry_ref = std::shared_ptr<const registry>;
class registry_builder {
    std::shared_ptr<registry> state_;
public:
    registry_builder();
    ~registry_builder();
    registry_builder(const registry_builder&) = delete;
    registry_builder& operator=(const registry_builder&) = delete;
    registry_builder(registry_builder&&) noexcept;
    registry_builder& operator=(registry_builder&&) noexcept;
    bool valid() const noexcept;
    explicit operator bool() const noexcept;
    bool contains(type_id) const;
    bool contains(guid) const;
    template<class T> bool contains() const;
    result<registry_ref> freeze() &;
};
namespace registration {
    template<class T> auto type(registry_builder&);
    template<class E> auto enumeration(registry_builder&);
    template<class T> auto extend_type(registry_builder&);
    template<class T> error native_type(registry_builder&);
}
template<class T> type resolve(const registry_ref& = {});
type resolve(const registry_ref&, type_id);
type resolve(const registry_ref&, guid);
type resolve(const registry_ref&, const type&);
type_range registered_types(const registry_ref&) noexcept;
template<class T> auto view(const registry_ref&, T&) -> basic_instance<access_mode_of_v<T>>;
template<class T> auto view(T&) -> basic_instance<access_mode_of_v<T>>;
template<access_mode A> result<basic_instance<A>> view(const registry_ref&, basic_instance<A>);
```

Registry 自身不可复制或移动，构造入口受控。contains 仅查询正式注册记录。子 Registration Builder 持有 weak_ptr<registry>，移动宿主不改变关联，宿主销毁或被替换后旧子 Builder 不关联新环境。成功 Commit 后不可重复提交；失败不部分提交，建议保留 Definition 以便重试。未提交子 Builder 不阻止 Freeze。所有修改入口集中检查 frozen_，旧子 Builder 即使能锁定已发布 Registry 也必须返回 invalid_state。

Freeze 成功消费 Builder；失败保留 Builder、原始记录和索引。重复 Freeze 返回 invalid_state。不公开冻结前的元数据句柄。不支持构建并发或重入，不引入 freezing 状态或 Freeze Hook。

## 2. 类型模型与索引

Native：存在原生 type_ops；Known：可通过当前 Registry 的运行时身份查找；Registered：存在正式 type_record。Registered 属于 Known；仅 Known Native 不具有 Record。动态描述类型仅预留表达能力，不要求实现。

```cpp
struct type_entry {
    const type_ops* native{};
    const type_record* record{};
};
using native_type_index = std::map<type_id, type_entry>;
using guid_type_index = std::map<guid, type_entry>;
struct property_index {
    std::vector<const property_record*> properties;
    std::vector<std::size_t> names;
    void swap(property_index& other) noexcept {
        properties.swap(other.properties);
        names.swap(other.names);
    }
};
struct prepared_type {
    type_record* target{};
    property_index index;
};
struct freeze_plan {
    std::vector<prepared_type> types;
    native_type_index native_index;
    guid_type_index guid_index;
};
class registry {
    friend class registry_builder;
    bool frozen_ = false;
    std::vector<std::unique_ptr<type_record>> types_;
    native_type_index native_index_;
    guid_type_index guid_index_;
    result<freeze_plan> prepare_freeze() const;
    void commit_freeze(freeze_plan&&) noexcept;
    error freeze();
    // 受控 Registration / Query SPI
};
```

构建和冻结共用两个索引；分别按值保存两个指针，不建立独立 Entry 所有权集合或 native_types_ 集合。map 是当前建议，性能优化延后 D13。

正式类型及显式 native_type<T>() 在 Commit 时进入索引；直接声明字段的原生类型在 Freeze 时收集，不递归发现 Capability 关联类型（D05）。内置标量通过 register_builtin_types(builder) 等显式入口登记，不隐式注入。nil GUID 不索引。相同 Native 重复登记幂等，Native 可升级为 Registered，反向登记不得清空 Record。重复正式注册及不同类型身份冲突拒绝。原生 GUID 与注册 GUID 的详细兼容规则延后 D10。

单次登记须原子更新 types_、Native/GUID Index；先检查冲突，插入失败回滚，不要求每次复制整个索引。可复用 include_native(indexes, ops, record) 内部辅助函数。Freeze 中失败直接丢弃 Plan。

## 3. 记录与继承

```cpp
struct type_record {
    gneiss::guid guid;
    gneiss::type_id type_id;
    std::uint32_t schema_version;
    string_name name;
    const type_ops* native;
    std::vector<property_record> declared_properties;
    property_index index;
    object_ops object;
    metadata extensions;
    bool enumeration;
    value_kind scalar;
    std::vector<enum_entry> entries;
};
```

枚举统一到 types_，删除 enums_。保留 Property Record 的 declaring_type / declaring_id 与基类地址调整机制。每个声明字段仅一份真实记录；有效字段索引合并基类和自身指针，按 ID 排序；names 保存按名称排序的下标。检查继承循环、缺失基类、有效字段 ID/名称冲突。指针建立后不移动、排序或扩容声明记录。暂不支持派生字段 Metadata Overlay。

## 4. Freeze 算法

Prepare 复制现有两个索引，校验身份及继承关系，按基类优先构建有效字段索引（使用基类 prepared_type 而非尚未提交的正式索引），遍历 declared_properties 收集直接原生类型，补充索引并校验最终一致性。所有可能失败的分配与校验在 Prepare 完成。Plan 仅拥有临时索引，不复制记录或 Metadata。

```cpp
void registry::commit_freeze(freeze_plan&& plan) noexcept {
    for (auto& p : plan.types)
        p.target->index.swap(p.index);
    native_index_.swap(plan.native_index);
    guid_index_.swap(plan.guid_index);
}
error registry::freeze() {
    if (frozen_) return error::invalid_state;
    auto plan = prepare_freeze();
    if (!plan) return plan.error();
    commit_freeze(std::move(*plan));
    frozen_ = true;
    return error::success;
}
result<registry_ref> registry_builder::freeze() & {
    if (!state_) return error::invalid_state;
    auto status = state_->freeze();
    if (status.failed()) return status;
    return registry_ref{std::move(state_)};
}
```

最终 Commit 不分配、不执行用户回调、不移动记录。验证容器交换及 result 成功构造的 noexcept 保证；若结果构造可能抛异常，须调整发布顺序。Prepare 异常或错误不改变原始数据；允许重试，但不可修复的已提交冲突可能需要重建 Builder。shared_ptr 移动转换不分配新控制块。

## 5. Context 与遍历

保留 type 的 registry_ref、type_ops*、type_record* 三成员。Record 必须属于关联 Registry。resolve<T>() 等价 resolve<T>({})；空 Registry 的运行时 ID/GUID 查询返回无效 Type。未注册原生类型仍可携带 Context；模板解析不自动增加索引。所有关联类型通过统一内部 resolve_native(r, ops) 继承 Context。原生 Type 可显式重新关联或移除 Context；动态描述仅支持原 Registry，跨 Registry 规则延后 D10。Instance 重新关联保留地址、原生类型和权限，不延长业务对象寿命；排除临时对象及重载歧义。Any 暂无直接重新关联 API；Property/Value Ref/Facade/View 重新查询或绑定。跨 Registry Capability Bind 拒绝。

registered_types 直接返回 type_range，空 Registry 返回空 Range；包括所有正式记录（含枚举），排除仅 Known Native。API 不保证顺序，当前保留注册提交顺序，不为 GUID 查询排序 types_。

保留 Range、Iterator 和元素句柄的 registry_ref。Range 不拥有记录但保活 Registry。property_range 及 iterator 的 records_ 改为 const property_record* const*；type_range 保留 const unique_ptr<type_record>*。按值返回句柄；统一 Arrow Proxy，验证 C++20 forward_iterator / forward_range。Arrow Proxy 内部地址仅在代理寿命内有效。

## 6. Metadata、Ops 与并发

保留共享只读 Payload、Metadata 复制语义及当前容器；登记默认拥有扩展值，不新增通用借用登记，不引入 Arena 或 Any 存储。冻结后描述及 Binding Data 不可变，禁止外部可变别名改变反射语义及 Registry 自身强引用环。Extension 指针和 string_view 是借用，调用者须保活来源。业务对象寿命独立。

Property Ops State 仅在源码确认无实际用途时删除字段及函数参数；若确有用途，保留并明确其不可变配置与生命周期契约。不引入独立 property_binding。

同一构建环境不支持并发或重入（含 Commit、Freeze、移动、销毁）；不同 Registry 可并行构建。冻结后并发只读，移除 shared_mutex，不承诺整个 Meta lock-free。禁止隐式延迟写入。线程间发布由调用方同步；同一个 shared_ptr 变量的并发修改需要同步。最后释放线程不限，Payload 析构须满足该契约。提供 Ops/析构代码的模块必须保活至相关句柄和值销毁；不引入模块 Token 或全局原子 Registry。

## 7. 迁移步骤

1. 引入 registry_builder，registry_ref 改为 shared_ptr<const registry>，受控构造及 weak_ptr 子 Builder。
2. 统一枚举记录、唯一 Property Record、共用 Native/GUID Index，保证登记原子性。
3. 实现 freeze_plan、Prepare/Commit、直接字段发现及失败保证。
4. 移除 create_registry/default_registry/freeze(r) 旧入口（旧 freeze(r) 改 builder.freeze()）；审查所有省略 Registry 的 resolve/view 调用；实现显式 Context 传播及重新关联。
5. 适配 Range 指针数组、统一迭代器接口、registered_types 返回值和枚举遍历语义。
6. 验证不可变性、移除 shared_mutex、检查 Property Ops State；执行编译、单元测试及可用的 ASan/UBSan/TSan。

## 8. 验收测试

| 类别 | 必须验证 |
|---|---|
| Builder | move-only；移动后旧子 Builder 正常提交；销毁/替换后拒绝；成功消费；重复 Freeze/Commit 拒绝；未提交子 Builder 不阻塞 |
| Freeze | 空 Registry 成功；缺基类失败后补充重试；继承循环、字段冲突、身份冲突拒绝；分配失败/异常保持原记录及索引；最终发布无异常 |
| 登记 | 两索引及记录原子更新；Native 幂等及升级；Registered 不被降级；nil GUID 不索引 |
| 发现 | 正式类型、显式 Native、直接字段可查；间接关联不自动索引；空 Registry 无隐式标量索引；模板解析不改变索引 |
| Context | 空 Registry 原生能力可用；运行时查询无效；关联类型传播；重新关联保持地址及权限；跨 Registry Bind 拒绝 |
| 继承 | 多层继承、ID/名称查询同一记录、正确基类地址调整、字段地址稳定 |
| Range | 包含枚举、排除仅 Known、空 Range；Range/Iterator/元素独立保活；Forward Iterator Concept |
| 生命周期 | Metadata 析构、无自身强引用环、无外部可变别名、模块寿命约束 |
| 并发 | 不同 Registry 并行构建、冻结后并发查询无数据竞争、无内部查询锁 |

## 9. 范围与待验证事项

不实现热更新、注销、Overlay/Snapshot、模块级事务、动态脚本存储、递归关联类型发现或提前性能优化。已撤销三状态设计、独占 Metadata、独立构建索引、唯一 Entry 集合、纯借用 Range 和强制类型排序；freeze_plan 明确保留。

本文代码为实现草案，未编译验证。需检查实际 Property Ops State 用途、Freeze 外部回调路径、result 无异常构造、索引回滚、现有类型身份规则、旧遍历调用方及省略 Registry 的调用点。内部辅助函数命名与文件拆分由实现决定。D10 负责身份细节，D13 负责性能。
