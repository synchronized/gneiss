---
document_id: meta-refactoring
title: Gneiss Meta 重构设计 v0.07（阶段草案）
version: '0.07'
status: draft
kind: refactoring
updated: '2026-11-28'
supersedes: '0.06'
dependencies:
- core-refactoring
- project-development-guidelines
- memory
- container
related:
- meta-core
- serialization-refactoring
- scene-prefab
legacy_filename: meta-refactoring-design-v0.02-draft.md
---


# Gneiss Meta 重构设计 — R06–R09 现行契约

本文为目标架构，不是源码实现说明。R06-01 至 R06-09 已确认；R07/R08 已确认，R09 已完成设计审查。文档整体 draft。以下现行契约优先于附录历史设计；附录保留未复审内容，不可据其中旧 API 直接实施。实现事实参见 meta-core（1bf61bd7）。

## 1. 类型与身份（R06-01、02、06A）

Native Descriptor 独立于 Registry；统一公共 `meta::type`。移除 Known/Registered 分类、known()/registered()、native_type<T>()、index<T>()、type_entry 和自动关联类型注册。`type<T>().commit()` 可为空注册；`extend<T>()` 可先于正式声明并创建记录。正式声明唯一仅在构建状态检查。`types(registry)` 枚举索引内全部类型。关联类型直接引用 descriptor 并继承 Registry 上下文，不要求进入索引。

```cpp
struct native_type_descriptor {
    type_id id;
    size_t size, alignment;
    const storage_ops* storage; // nullable
    native_type_ops native;
    std::span<const capability_entry> intrinsic_capabilities;
};
class type {
    const registry* registry_ = nullptr;
    const native_type_descriptor* native_ = nullptr;
    const type_record* record_ = nullptr;
public:
    bool valid() const noexcept;
    type_id id() const noexcept;
    guid stable_id() const noexcept;
    bool same_native_type(const type&) const noexcept;
    template<class T> bool is() const;
    const meta::registry* registry() const noexcept;
    size_t size() const noexcept;
    size_t alignment() const noexcept;
    friend bool operator==(const type&, const type&) noexcept;
};
```

布局为候选，64 位常见估算 24 B，未实测。有效 type 必须具有 native；不支持纯描述动态类型作为当前目标。归一化 remove_cvref_t，指针不解引用，保留 pointee const；volatile 借用拒绝。描述地址不是公共类型身份；跨模块 ABI/ODR 必须一致。无全局 descriptor registry。

`resolve<T>()` 无上下文；`resolve<T>(r)` 即使未注册也返回带上下文的 native fallback；`resolve(r,id/guid)` 仅查索引，失败无效。`resolve(r,type)` 与 `make_any_ref(r,any_ref)` 显式重绑定，保持原生身份、地址、权限；不修改 Registry。不允许直接重绑定 property/value_ref/capability/any。

相等与 hash 使用 native ID + Registry 实例身份；两个无效 type 相等但 same_native_type 为 false。原生 cast/set/move_from 只要求精确 native ID 和权限，允许跨 Registry；Property/Capability bind、value_ref.set(any_ref) 和 Plan 执行要求匹配上下文。稳定 GUID 可空；非 nil 在单 Registry 唯一，同一持久化体系保持稳定，不是 ABI 或 Schema hash；不设全局 GUID 管理器。

## 2. 原生操作（R06-03）

Core storage_ops：size、alignment、destroy noexcept、可选 copy_construct、relocate_nothrow。Meta native_type_ops：可选 value_construct、copy_assign、move_assign。Value initialization 使用 construct_at(p)，不保证业务不变量。Meta 引用 Core 操作表，不重复生成；owned_object 的 delete/base adjustment/dynamic type 独立。Relocate 构造目标并结束源生命周期，要求非重叠存储及无异常构造/析构；不采用任意 memcpy。SBO 仅适用于尺寸对齐合格且可无异常搬迁的类型；不可移动对象可直接堆构造。暂不增加运行时 move_construct、native swap、equality/hash。Traits 可禁用操作，不改变原生语义；标准容器 traits 假阳性需适配。公共 API 检查类型、权限、可用性并返回 error，原生异常传播。无异常析构不满足时可识别/借用但不可进入要求 noexcept 销毁的拥有存储；descriptor 独立保存 size/alignment，storage 可空（R08-05）。

## 3. Registry（R06-04、06A）

不可变描述集合，不是业务服务。应用通常一个主要 Registry，支持独立测试/工具/快照；无默认全局、Parent、Overlay、Merge、动态增删、generation。模块提供登记函数，应用组合。Registry 不可复制/移动。native ID 索引直接拥有 type_record，GUID 索引借用记录；内部容器布局可优化。Registry 只保存显式注册/扩展及必要关系，不保存关联类型闭包。关联类型查询时附加上下文并查询可选记录。Serialization Plan Set 独立持有 Registry。

## 4. Builder 与 Freeze（R06-05、06A）

```cpp
class registry_builder {
    std::shared_ptr<build_state> state_;
public:
    template<class T> type_builder<T> type(guid stable_id = {});
    template<class T> extension_builder<T> extend();
    result<registry_ref, build_diagnostic> freeze();
};
```

主 Builder move-only；子 Builder move-only，weak_ptr 观察主状态，独立候选描述，显式 commit。成功消耗候选，失败保留且不部分提交；析构丢弃，不自动提交。正式类型结构唯一来源，扩展可多次提交但键不可重复。允许先扩展后声明、先引用后登记。外部 property_metadata 以声明类型和稳定名称定位，不改结构，不覆盖继承属性。重复正式声明、GUID、属性名、Metadata 类型、Capability Contract、候选关系拒绝，不 Last Write Wins。静态 Capability 配置见 §10，整体覆盖。

Commit 校验局部错误；Freeze 校验完整继承、属性扩展、关系、Capability 配置、必要跨类型约束（如 Representation 循环）。不进行 Serialization 资格校验。不再有通用发现队列或固定 visit_related_types 成员；协议按需遍历。Prepare 分配全部最终数据及共享控制块，失败保持已提交内容；Nothrow Commit 转移所有权、安装索引并发布。成功消耗主 Builder，失败可补充后重试；无法补充修复的错误需重建，不提供完整编辑系统。未提交子 Builder 不阻止 Freeze，成功后不能提交。独立 Build State 与 Registry，记录可通过 unique_ptr 转移保持地址。构建独占、禁止重入，不支持并行修改；发布由调用者同步。

## 5. 类型关系与扩展发现（R06-06、06A、08）

编译期生成描述，运行时消费描述；擦除后不能恢复 T。Capability Traits 提供直接语义关系，避免机械展开模板参数或重复全局 related_types traits。关联 descriptor 用延迟 thunk，避免递归静态初始化；模板递归仍须独立约束。无强制 Extension Pack、万能运行时模板 Provider、Native Type Family、Intrinsic Metadata。Intrinsic/Storage/Native Traits 在所有实例化位置一致；领域 Traits 只在显式登记入口生成。默认策略发现见 §10.4；不能以 Capability 存在或 owning 自动授权。

## 6. Property（R06-07、07A；07B 沿用旧无状态方向）

Property 为具有稳定逻辑名称和访问协议的值位置。移除 property_id；名称在整个有效属性集合唯一，StringName 驻留编号不持久化，持久化字符串内容。C++ 成员名/显示名独立，逻辑名称改动需 Schema 及所有持久化路径迁移。无复合 key、无 override、无继承 Metadata overlay。

```cpp
struct property_record {
    string_name name;
    const native_type_descriptor* declaring_type;
    const native_type_descriptor* value_type;
    const property_ops* ops;
    metadata_set metadata;
};
struct property_ops {
    const void* (*borrow_const)(const void*);
    void* (*borrow)(void*);
    error (*read_construct)(const void*, void*);
    error (*write_copy)(void*, const void*);
    error (*write_move)(void*, void*);
};
```

Ops 可选，无 state；NTTP 成员、Getter/Setter、符合约束的无捕获 lambda。普通参数成员指针及捕获运行时状态不引入。`property<&T::member>("name")`；完整配置候选 `property(property_of<&T::member>("name").metadata(data))`，由 Type Builder 一次提交，无独立事务。Getter T&/const T&/T 统一逻辑 T，保留访问权限；T* 不解引用，T&&/volatile 借用不支持。Setter 精确 T、const T& 或 T&&，void/error；无隐式转换，支持 move-only 安装，见 §11.2。Getter+Setter 默认禁止可变借用，显式允许且真实可变引用时才开放。错误返回保持目标属性值，异常不保证回滚。read_construct 成功目标活、失败未构造。

声明类型唯一拥有记录，继承索引引用原记录；declared_properties()/properties() 分别自身/有效集合，property(name) 查有效集合。名称排序数组，按一致比较器二分查询；无需 ID 索引。公开无歧义基类转换用 typed static_cast thunk，非固定 offset；支持多继承及单路径虚基转换，拒绝多条反射路径（包括合法虚菱形）。Freeze 预解析转换路径，bind 先调整宿主地址再调用 Ops。Locator 仅宿主地址+Ops，权限由受控构造保证。原 R06-07 其余继承限制作为保守目标，尚无实际测试。

## 7. Metadata（R06-08）

Key 为归一化 Metadata 原生 type_id，每目标每类型一个值。Type/Property 支持 metadata<T>() -> const T*，缺失 nullptr，借用寿命依赖 Registry。复用 Core erased_storage 独占拥有，非 meta::any，不需要每 payload shared_ptr。SBO 大小未定；线性查找起步。Capability 与 Metadata 语义独立，底层可复用；Capability binding<C> 保存 Ops + Data，不能将 Data 拆成独立 Metadata。静态 binding 不复制，Registry binding 拥有。Property 不提供独立 Capability，访问其 value_type 的 Capability。Freeze 后逻辑不可变，间接数据也须遵守；无运行时缓存。

## 8. 生命周期与模块（R06-09）

Native Code、Registry、业务对象三种寿命独立。公共 type/property/any_ref/any/value_ref/facade/view 非拥有 Registry；仅显式 registry_ref Owner（包括 Plan Set）保活；any_ref/value_ref/view 借用业务对象，any 仅拥有；Metadata 指针仅借用。Registry 内部只保存非拥有描述引用，不保存强持有自身的公共 Handle；扩展数据禁止直接或间接所有权循环，析构不得依赖其他描述仍有效，不抛异常。最后引用可能任意线程释放，线程亲和由应用管理。Frozen Registry 并发只读，独立 Handle 副本可跨线程，同一 Handle 修改及业务对象访问由调用者同步；不增加线程/lifetime token。

原生代码与静态描述由外部保活，涵盖无 Registry 的 Any、Core Storage、Owned Object。第一版静态链接/长期驻留模块，不承诺任意卸载或 C++ Hot Reload，不引入 Module Lease。Runtime Type ID 不证明 ABI；不兼容原生定义不能共存。新 Registry 快照不改变旧 Handle；旧 Owner 必须保活至旧 Handle 停止使用；应用可在新 Registry 与新 Plan 均成功后同步发布环境，失败保留旧环境。Base <- Core <- Meta <- Serialization 为依赖方向（上层可直接依赖更低层），无反向依赖。

## 9. 待决与验证

R07/R08 现行契约见 §10–12；R09：跨模块整合。尚未编译、测量布局/性能、验证 ABI、异常安全、线程销毁。R05-03 Plan 方向沿用但原独立确认记录不完整。Property 名称迁移与历史整数 ID 数据兼容不在本次实施范围。历史附录中所有与上述契约冲突的 Known Type、type_entry、property_id、state、递归索引、旧类型分类和 API 均被替代。

## 10. R07 Capability Contract（已确认，替代历史 D05/D07/D09 冲突内容）

### 10.1 通用装配（R07-01/02/02A）

Capability 开放、非互斥；Native Ops、Property、Metadata、Capability 分离。无 object/record、choice、flags、serializable、installable 等公共协议。`capability_binding<C>{ops,data}`，空 Data 可用 `[[no_unique_address]]`；Traits/Model、Facade/View 按需。静态 intrinsic 与 Registry 使用同一 Binding 布局；Registry 整体覆盖 intrinsic，不逐操作回退、不合并 Data、不提供 configure_capability。重复 Contract 拒绝。Binding 不可变，无运行时缓存或强 Registry 自循环。

`Contract::validate(binding)` 可选局部校验，静态尽可能编译期检查；`validate_context(context,binding)` 可选冻结校验。候选索引完整后执行，只读访问原生描述及有效 Binding，不暴露未冻结公共 Handle，不保留 context，不自动安装依赖，不做业务对象或持久化校验。未注册 intrinsic 的上下文约束在绑定或 Plan 构建时按需验证；已登记类型可 Freeze 提前验证，诊断 ABI 待实施。Facade bind 要求同 Registry 与匹配原生类型；绑定 Any Ref 而非 Value Ref，临时写回由 ref.modify 管理。

### 10.2 类型支持范围（R07-05B）

Native Descriptor/Any Ref 不要求默认构造、复制、移动；Any 拥有值只要求对应构造可行及无异常析构，原生移动与复制均非统一前置条件；持久化按实际操作路径验证。不支持通用不可移动元素原地构造或任意构造函数反射。Owned Object 实际对象无需移动或复制。特殊业务对象由领域工厂/Codec 处理。Core 底层仍可堆上直接构造不可移动对象。

### 10.3 内置协议及核心操作（R07-03 至 R07-10、12A）

| Contract | 类型信息 | 对象操作（概念签名） |
|---|---|---|
| scalar | canonical kind | read/write；构造见下文 |
| enumeration | underlying type、entries | read/write |
| sequence | element_type、fixed_extent、owns_elements、coverage | size、at、insert(index,any&&)、erase、move |
| sequence_identity | 依赖 sequence | identity_at、find_index、insert(index,guid,any&&) |
| map | key_type、mapped_type、ownership、coverage | size、contains、find、visit、insert(key,any&&)、erase |
| set | key_type、ownership、coverage | size、contains、visit、insert(key)、erase |
| optional | value_type | has_value、value、emplace(any&&)、reset |
| variant | alternative_count、alternative_type(index) | index、value、alternative(index)、emplace(index,any&&) |
| owned_object | base_type、candidates | has_value、dynamic_type、object、emplace(type)、reset |
| representation | representation_type | to_representation、from_representation（Facade） |
| identity_reference | domain、target_type | read、write |

只读 View 不开放修改；浅 const，不提升权限。`resizable` 表示插入/删除成组支持，不表示当前容量足够；`reorderable` 表示重排支持。减少 can_xxx，不引入通用 flags；unsupported 由 error 表达。固定/动态/只读常见模式，不支持任意操作组合。Variant 通用可切换适配要求所有分支可安装，否则只读。empty/append/clear 等按需组合，不必独立 Ops。已有值修改由 Value Ref 负责，无容器 update/replace/upsert。所有安装以纯拥有 any&& 交付，底层使用原生地址，成功清空候选，预检查失败保持，进入原生操作后失败或异常候选仍活但值可能改变。Set Key 复制，Owned Object 直接创建实际对象是例外。

**Scalar（D07 沿用）**：六种 canonical 类型 bool/int64_t/uint64_t/float/double/string_view，typed ops variant，read/write/construct 可选；精确 canonical 类型访问，数值转换用 Core numeric_cast lossless/allow_precision_loss，不隐式 bool/string 转换；string_view 借用，默认不持久化。GUID 不单独设 Capability；long double 不默认适配。scalar_convert 显式转换，写入 ref 时用候选 Any 或借用，禁止隐式回退。Scalar/Enum 独立 construct Ops 是否也可由默认构造+write 收敛尚未单独确认。

**Enumeration（R07-03）**：独立 cap，enum 不默认 scalar。值为 variant<int64_t,uint64_t>，真实 underlying descriptor；read/write/construct；名称唯一，同值别名允许，首登记为 canonical。未知值可读；默认 unscoped 只写已声明值，避免 C++20 无法可靠识别固定底层 unscoped 的范围风险。scoped 按底层范围检查。Flags 为 Metadata/显式契约。intrinsic 可无 entries；Registry 整体绑定提供 entries。保留 `registration::enumeration<E>(registry...).value(name,e).commit()` 风格便利入口，转发 Type Builder（`enumeration_of<E>()` 配置候选），不建立独立记录/事务。

**Sequence（R07-05/05A）**：有序同质逻辑元素，不保证 O(1)，支持 vector/array/C array/deque/list/span/vector<bool> 等合适适配；string 默认 scalar，tuple 不默认 sequence。fixed_extent 与 resizable 独立；owns_elements 描述逻辑元素所有权，span 为 borrowed。at 返回带错误的 Value Ref，定位 host+binding+index，重排后仍是该 index。move 目标为移动完成后的 index。原生容器实际操作约束不能仅靠 requires 声明判断。Sequence Identity 独立依赖 sequence；GUID 非 nil 且唯一，identity_at/find_index；显式嵌入身份适配或 Core identified_sequence<T>，无自动 sidecar，无 set_identity。移动/重排/替换保持身份，插入由调用者提供新 ID 或恢复旧 ID；身份感知插入原子维护值与身份。嵌入身份的可写借用可能绕过约束，仍需验证，不能承诺任意原生代码安全。

**Map/Set（R07-06/06A）**：拆分，唯一 Key，可复制，Key 只读，精确类型和上下文，无隐式转换。Map find 返回 Value Ref，持有 Key 副本，按原生 comparator/hash equivalence 重新定位；删除后不可用，重新插入等价 Key 后恢复。无 multimap/multiset、rename_key、operator[]、upsert。insert 已存在失败，erase 不存在失败。同步 visit，禁止同容器结构修改，Key/Value 作用域借用以避免每元素分配 Locator；不承诺 unordered 遍历稳定顺序。自定义 Key 可用于 Meta，持久化另行验证。

**Optional/Variant（R07-07/07A）**：独立协议。Optional value() 可返回有效但 unavailable 的 Locator；set 不创建内部值，emplace 重建，reset 销毁。Variant index() 为 optional<size_t>，nullopt 表示 valueless_by_exception，不等于 None；重复原生类型允许，以 index 区分。alternative(index) 固定分支，value() 取当前分支 Locator，切换后旧 Locator 不可用，切回可恢复；旧原生借用不恢复。Meta 不禁止嵌套 Optional，默认持久化另有限制。

**Owned Object（R07-08）**：独占所有权协议，不适用于普通指针/shared_ptr；实际完整对象地址与实际 native ID 配对，不能把 Base 子对象地址当 Derived。object() 返回 Any Ref，不新增 Locator。`.polymorphic_as<Base>()` 独立于 `.base<Base>()`，显式候选登记；typed Base/Derived thunk 直接默认构造候选 Owner 中实际对象，再移动 Owner；无需 Derived 移动/复制。非默认构造走显式 Codec/领域工厂。原生直接创建不受 Registry 候选限制；动态创建受限。其他 Owner 实现必须匹配其专用创建协议，候选表布局及未注册实际类型 descriptor 解析待定。无 release/adopt/clone。

**Representation（R07-09）**：单 Registry 每类型一个 Binding，T↔R 单步显式转换，允许单向，两个方向都缺失非法；返回拥有型 Any，未初始化 destination 成功构造、失败未构造。移除 decode_into，恢复用候选+Native Move Assignment；无 View/Locator、无自动链式转换。允许链，循环拒绝，Freeze 和 Plan 检查各自范围。命名 to_representation/from_representation，能力查询最终命名待定；不承诺无损，持久化往返由契约负责。

**Identity Reference（R07-10）**：Domain 为 runtime_type_of<DomainTag>()，Target Type 为声明目标 native descriptor；read()->guid、write(guid)->error，nil 空，empty/reset 组合；默认构造+write，无独立 construct。无 Domain GUID/Registry、resolve/load/handle/目标存在性验证；领域负责解析、生命周期、重映射。Asset/Object Ref 保持独立，单 GUID 强类型协议，不支持通用复合身份。

### 10.4 默认策略的结构语义（R07-11/12）

持久化授权与策略推导分离；Meta 不提供 serializable。Sequence/Map/Set 等存在局部投影歧义的结构协议提供 ownership 与 value_coverage（partial/complete，命名候选）；标准拥有容器声明 complete，自定义默认保守 partial。complete 表示完整逻辑值而非持久化授权。Serialization 只在已授权值上推导唯一合法策略；显式策略/禁止优先，歧义或缺失报错。详见 serialization-refactoring。

## 11. R08 值访问现行 API（已确认）

### 11.1 Any、Any Ref 与创建（R08-01/03/06）

Any 纯拥有，move-only，空/内联/堆由 Core erased_storage 管理；不再有 borrowed/const_borrowed、is_owned 或额外 union。`meta::type` 非拥有 Registry；Any 清理依靠静态 Storage Ops，不查询 Registry。Any Ref 仅借用真实对象，Value Ref 拥有 Locator 借用宿主。Any const 只读；Any Ref/Value Ref/View 浅 const。禁止从临时 Any borrow/try_cast（含 const&&），禁止借用临时原生对象；临时 Any Ref 可用于建立 Locator。所有借用不保活业务对象，不检测悬空。

```cpp
// 概念签名，约束及错误类型待实现
template<class T, class... Args> any make_any(const registry&, Args&&...);
result<any> make_any(meta::type); // value initialization
result<any> copy_any(const_any_ref);
template<class T> auto make_any_ref(const registry&, T&);
template<access_mode A> basic_any_ref<A> make_any_ref(const registry&, basic_any_ref<A>);
template<class T> auto make_value_ref(const registry&, T&);
template<access_mode A> basic_value_ref<A> make_value_ref(basic_any_ref<A>);
```

移除 view/construct/materialize/make_locator 普通入口；重绑定 make_any_ref(registry,source) 专门重载，不能借用 Handle 自身。Any 提供 empty/type/borrow/borrow_const/reset/clone（copy_any 便利）及 try_cast<T>()；不提供 set。Any Ref 提供 valid/type/as_const/try_cast<T>()，精确 native 类型，模板 const 与 Access 共同决定返回指针，拒绝引用和 volatile；移除 try_cast_const。Any Ref 可写时提供 set(const_any_ref)、set(any&&)、move_from(any_ref)，原生赋值允许跨 Registry，源 move_from 仍活。Any 安装成功清空。无隐式转换或隐式复制。Value Ref 不直接 try_cast。

### 11.2 Value Ref 与 Property（R08-02/02A）

```cpp
// Property Ops；Value Ref Ops 对应使用 locator 参数
struct property_ops {
    const void* (*borrow_const)(const void*);
    void* (*borrow)(void*);
    error (*read_construct)(const void*, void*);
    error (*write_copy)(void*, const void*);
    error (*write_move)(void*, void*);
};
// basic_value_ref<Access> 公共操作
// valid, available, type, readable, writable, const_borrowable, borrowable
// try_borrow_const(), try_borrow(), read() -> result<any>
// writable only: set(const_any_ref), set(any&&), modify(callback)
```

read 始终拥有：可借用时复用 copy_any，按值 Getter/Proxy 用 read_construct；不可复制成员仍可借用。两个 set 重载保留直接复制赋值/Setter 路径，避免临时 Any、额外搬运及丢失目标 Buffer 复用；移动安装用候选 Any。Setter 精确 T/const T&/T&&，void/error；T& 不支持，T&& 的复制路径可显式复制候选。正式 Setter 默认禁止可写借用。无 set_copy/set_move/modify_copy/get/copy/read_value/write_value。查询区分独立读取、正式安装、借用、位置可用；不增加逐写入模式 can_xxx。writable 不承诺两个 set 重载都支持，具体失败返回错误。

modify 优先真实可写借用，否则检查可写入，read 候选、同步回调、成功 set(move(candidate))；不可用等错误不能被当成不支持借用而吞掉。直接借用路径失败可能部分修改；候选路径回调失败不写回；无外部副作用回滚。可选同步只读 visit 优先借用，否则临时 Any，是否公开待实际需求。所有语义操作同 Registry。成功消费 Any；预检查失败保持，进入原生操作失败/异常候选仍活但值可能变化。源目标别名检查待实现。

### 11.3 Locator（R08-04/05）

开放 Locator Model，`basic_value_ref<A>{type,ops*,erased_storage<32>}`（候选布局）；Core Storage move-only，Value Ref 复制内部 clone，创建时要求 Locator 可复制，复制可抛异常，移动 noexcept。无封闭 variant 或专用 storage。Ops 含 readonly_ops、available/readable/writable/borrowable/const_borrowable、borrow、read_construct、write_copy/write_move 等；只读降级不可提升权限。Locator 不缓存实际元素地址，不拥有业务宿主。

Direct=address+必要原生 Ops；Property=调整后的 host+ops；Sequence=host+binding+index；Identity=host+binding+guid；Optional=host+binding；Variant=host+binding+index；Map=host+binding+shared_ptr<const any> Key。Map Key 共享只读，Path 可复用；创建通常有分配，Visitor 走作用域借用。Key 逻辑比较由 Map Binding 决定，无通用 equals/hash。扩展工厂 `meta::extension::make_value_ref<Locator>(value_type,host,args...)` 候选，受控继承 host 权限与上下文。Locator 不引入业务状态、缓存或生命周期管理器。32 B SBO 未实测，比较 16/24/32 B；不承诺整个 Value Ref 大小。

### 11.4 Path（R08-07）

`meta::property_path` 改为 `meta::value_path`，与 `core::value_path` 独立。复用 property_step/name、index_step、identity_step；Meta key_step 持有共享 const Any，optional_step 显式，alternative_step 固定 index，owned_object_step 固定预期 native type_id。Core 使用持久化 Key 与完整 tagged_step，Optional 透明。分支不匹配失败，不自动创建或切换；动态无身份 index 不稳定。无 Compiled Path/缓存。

```cpp
template<access_mode A> result<basic_value_ref<A>> resolve_path(basic_any_ref<A>, const value_path&);
result<any> read_path(const_any_ref, const value_path&);
error set_path(any_ref, const value_path&, const_any_ref);
error set_path(any_ref, const value_path&, any&&);
template<class F> error modify_path(any_ref, const value_path&, F&&);
```

空路径为根 Direct Ref。resolve 中间必须可按请求权限借用，叶可为 Getter；read 中间临时 Any 保活至递归结束，结果独立拥有。set/modify 中间递归复用 modify，内层成功才外层写回；set 叶直接 set，支持只写属性，不读取旧值。无独立写回栈/事务，外层失败不保证恢复已消费 Any；回调不得让临时借用逃逸。移除 copy_path/edit_path/write_path；持久化转换由 Serialization Plan 决定。深度限制待实现。

## 12. R07/R08 验收与 R09 待决

确认的是目标契约，不是源码实现。重点测试：整体 Binding 覆盖/冻结失败原子性/未注册 intrinsic 依赖；只读权限及临时借用编译拒绝；move-only 属性与容器；复制写入复用 Buffer；Any 安装预检查/原生失败/外层 Setter 失败；Locator 失效与恢复、Map Key 分配、身份保护；Optional Null 歧义、Variant valueless、Owner 多继承地址、Representation 循环、引用扫描。R09 已审查模块边界与迁移顺序，错误码具体枚举及 ABI 待实施；具体签名、SBO、性能未验证。

## R08M 内存与容器集成（现行补充）

遵循 memory、container。Any 与 Locator 使用普通堆/SBO，向 erased_storage 的 emplace/construct/clone 传模块 Tag，不增加公共 Resource 参数或状态；Map Key 通过长期 Tagged Resource 的 allocate_shared 管理，内部 Any 分配可仍归 meta.any。Registry Builder/Frozen、Metadata、Binding 使用模块普通堆，Arena 优化延期；最后引用可在任意线程释放。Native Ops 不增加 allocator 参数。

Any 拥有原生对象，不保活其 Resource；clone 只遵循原生复制，非深层迁移。适配 std::vector<T,A>、符合语义的 basic_string<char,Traits,A>，覆盖 Gneiss/PMR/STL；vector<bool> 代理，不保证连续借用。Scalar string_name 读 view，写 intern 需明确授权；string_view 只读。注册名称显式 intern，查询不创建 Entry，Meta Path Property Step 使用 string_name；Core Path 保存拥有字符串。未知外部字段不得自动 Intern。容器 Resource 不属于逻辑值；不同 Resource 移动可能分配抛异常，swap 要求等价，不能仅凭 noexcept trait 判定安全。旧附录内存待决条款由本节取代。


## R09 生命周期与访问验收

registry_ref = std::shared_ptr<const registry>；普通入口接受 const registry&，Handle 保存非拥有指针。type 保留 Registry/Native/Record 三指针，未登记 native fallback 不变。Any 析构/reset/empty 不查询 Registry，其他反射操作要求上下文有效；原生对象自身及静态 Ops 代码仍须有效。valid 只检查结构，available 在 Host 存活前提下检查位置。Any 移动/swap 不保证旧借用；Owned Object 移动保持地址。Registry 替换须保留旧 Owner 至操作和缓存结束；不增加 token、generation 或 shared_handle。

readable 表示可生成拥有型结果；writable 表示至少一种写入，不能推导具体 set 重载。不可移动 Any 可直接堆构造，不意味着支持原生安装；Adapter 不实例化不合法操作。原生异常传播，预检查失败不消费候选，成功消费，原生失败后候选仍活但可能改变。Setter 返回错误须保持目标逻辑值；异常及外部副作用不承诺回滚。Registry commit/freeze 采用 Prepare/无异常 Commit；永久 Intern 等副作用不回滚。扩展数据不得借用短于 Registry 的 Resource，不得持有自身 Owner。

公共错误语义：invalid handle、type/context mismatch、unavailable、unsupported、read-only、out of range、duplicate identity、invalid argument、registration conflict、validation failure；具体枚举待实现。Frozen Registry 安全发布后并发读，业务对象同步外部负责。



## 历史基线附录（仅供追溯，禁止作为实施契约）
# Gneiss Meta 重构设计 v0.03（阶段草案）

状态：R02-07 阶段整理，非最终 v0.03。D01–D08 为历史技术基线，以下保留 Meta 相关原文；新 R 系列决策优先。Core、Serialization、Scene、Editor 内容已分流，历史全文见 archive。开放 Capability 暂保留，不代表已决定最终实现。D09-04 及以后未确认。

## 新对象模型与反射约束（R01–R02-07）

非侵入式反射；普通 view 默认静态类型，不自动从任意基类指针发现派生类型。动态类型由 Owner 或托管系统明确提供。业务基类按需，不强制 RTTI 或全局 object。持久化只支持明确的值、拥有型多态、对象身份引用和资产引用；普通指针不参与默认持久化。Meta 的借用与拥有仍保留，不等同业务所有权。Type ID 来自 Base，不能持久化。详见项目规范与 Core。

## 多态访问与动态构造（R02-05）

Native Inheritance、Reflected Inheritance、Polymorphic Construction 独立。仅显式注册 Base/Derived 组合允许动态构造；不自动展开祖先，不引入全局工厂或额外 Family ID。

```cpp
builder.object<sphere>()
    .base<shape>()
    .polymorphic_as<shape>()
    .property<&sphere::radius>("radius");
```

Registry 以 Base Type ID 查询类型族，以 Base/Derived ID 查询构造关系；冻结时验证重复、合法继承、非抽象、构造协议及持久化类型身份。Inspector 候选列表来自该关系，不扫描全部类型。具体索引布局待定。

```cpp
struct polymorphic_constructor {
    type_id base, derived;
    error (*construct)(void* destination);
};
template<class Base, class Derived>
    requires std::derived_from<Derived, Base>
error construct_polymorphic(void* destination) {
    auto& owner = *static_cast<owned_object<Base>*>(destination);
    owner.template emplace<Derived>();
    return {};
}
```

内部擦除调用必须验证目标确为对应 Owner 类型。直接构造 Owner，不经过 Any；支持不可移动对象。默认构造优先，自定义工厂可提供受约束的构造参数，必须产生声明的 Derived；最终签名未定，不开放任意裸指针接管。需要完整存档数据才能构造的类型走专用 Serialization Adapter（边界待定）。Meta 不接收 Serialization Context，不引入通用构造参数反射。

Polymorphic Capability 通过外部 traits 读取 Base 类型、实际类型 ID、完整对象地址、空态、当前值及重置/切换；构造关系属于 Registry，不强塞入单类型 Capability Data。实际类型由当前 Registry resolve，未知类型返回错误。候选 Owner 创建、恢复及无异常提交的擦除接口待定；不能直接把旧 Owner 替换后再恢复。原生构造异常遵循既有 RAII 规则。

## Variant / Owned Object（R02-06）

保留独立 Variant 与 Polymorphic 协议，共享 Alternative + Value 的语义，不提前实现 Choice View/Capability；Optional 独立。Variant 运行时 index、持久化 stable alternative ID；允许同类型重复分支。Owned Object 运行时 Type ID、持久化 Type GUID；候选列表 index 不持久化。分支切换属于结构修改，当前分支可编辑成员。Variant 可能 valueless_by_exception，不能承诺统一强异常保证；Owner 候选成功后 swap。原生路径增加多态分支访问的具体 step 类型待定，必须检查当前实际类型，不隐式切换。持久化映射见 Serialization。

## D09-01–03：已确认但暂缓实施

```cpp
struct empty_capability_data {};
template<class C> struct capability_binding {
    typename C::ops_type ops;
    [[no_unique_address]] typename C::data_type data;
};
```

静态与 Registry Binding 同布局，Ops/Data 按值；Facade 持有 type 与 Binding 指针，View 持有 instance 与 Binding 指针，借用寿命由上下文保证。Registry configure 完整替换 Data、复用静态 Ops，不替换/禁用静态 Ops。Data 可参与 Contract 明确规定的操作，Facade/View 传递 const Data&；允许受控回调，不允许绕过 Ops 协议或逻辑可变缓存。无需统一 invoke 适配器。关联类型发现使用最终 Binding。Data 不强制默认构造；Model 生成合法静态 Binding，必需配置可仅 Registry 注册。静态存储期、发布后不可变，优先 constexpr，不强制；动态初始化避免递归发现。能力存在、Binding 合法、具体操作可用三者独立；可选配置缺失不隐藏能力，非法或缺失必需配置不得发布。不引入全局 Ready 状态。验证时机/跨类型验证 D09-04 未确认。开放与固定槽位的选择等待实际性能、空间、编译及上层复杂度评估。

# D01–D08 Meta 技术基线摘录（原章节编号）

## 1. Registry 与冻结发布

### 1.1 生命周期与公共 API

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

### 1.2 类型模型与索引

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

### 1.3 记录与继承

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
    std::vector<enum_entry> entries;
};
```

枚举统一到 types_，删除 enums_。保留 Property Record 的 declaring_type / declaring_id 与基类地址调整机制。每个声明字段仅一份真实记录；有效字段索引合并基类和自身指针，按 ID 排序；names 保存按名称排序的下标。检查继承循环、缺失基类、有效字段 ID/名称冲突。指针建立后不移动、排序或扩容声明记录。暂不支持派生字段 Metadata Overlay。

### 1.4 Freeze 算法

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

### 1.5 Context 与遍历

保留 type 的 registry_ref、type_ops*、type_record* 三成员。Record 必须属于关联 Registry。resolve<T>() 等价 resolve<T>({})；空 Registry 的运行时 ID/GUID 查询返回无效 Type。未注册原生类型仍可携带 Context；模板解析不自动增加索引。所有关联类型通过统一内部 resolve_native(r, ops) 继承 Context。原生 Type 可显式重新关联或移除 Context；动态描述仅支持原 Registry，跨 Registry 规则延后 D10。Instance 重新关联保留地址、原生类型和权限，不延长业务对象寿命；排除临时对象及重载歧义。Any 暂无直接重新关联 API；Property/Value Ref/Facade/View 重新查询或绑定。跨 Registry Capability Bind 拒绝。

registered_types 直接返回 type_range，空 Registry 返回空 Range；包括所有正式记录（含枚举），排除仅 Known Native。API 不保证顺序，当前保留注册提交顺序，不为 GUID 查询排序 types_。

保留 Range、Iterator 和元素句柄的 registry_ref。Range 不拥有记录但保活 Registry。property_range 及 iterator 的 records_ 改为 const property_record* const*；type_range 保留 const unique_ptr<type_record>*。按值返回句柄；统一 Arrow Proxy，验证 C++20 forward_iterator / forward_range。Arrow Proxy 内部地址仅在代理寿命内有效。

### 1.6 Metadata、Ops 与并发

保留共享只读 Payload、Metadata 复制语义及当前容器；登记默认拥有扩展值，不新增通用借用登记，不引入 Arena 或 Any 存储。冻结后描述及 Binding Data 不可变，禁止外部可变别名改变反射语义及 Registry 自身强引用环。Extension 指针和 string_view 是借用，调用者须保活来源。业务对象寿命独立。

Property Ops State 仅在源码确认无实际用途时删除字段及函数参数；若确有用途，保留并明确其不可变配置与生命周期契约。不引入独立 property_binding。

同一构建环境不支持并发或重入（含 Commit、Freeze、移动、销毁）；不同 Registry 可并行构建。冻结后并发只读，移除 shared_mutex，不承诺整个 Meta lock-free。禁止隐式延迟写入。线程间发布由调用方同步；同一个 shared_ptr 变量的并发修改需要同步。最后释放线程不限，Payload 析构须满足该契约。提供 Ops/析构代码的模块必须保活至相关句柄和值销毁；不引入模块 Token 或全局原子 Registry。

### 1.7 迁移步骤

1. 引入 registry_builder，registry_ref 改为 shared_ptr<const registry>，受控构造及 weak_ptr 子 Builder。
2. 统一枚举记录、唯一 Property Record、共用 Native/GUID Index，保证登记原子性。
3. 实现 freeze_plan、Prepare/Commit、直接字段与递归 Capability 关联类型发现及失败保证。
4. 移除 create_registry/default_registry/freeze(r) 旧入口（旧 freeze(r) 改 builder.freeze()）；审查所有省略 Registry 的 resolve/view 调用；实现显式 Context 传播及重新关联。
5. 适配 Range 指针数组、统一迭代器接口、registered_types 返回值和枚举遍历语义。
6. 验证不可变性、移除 shared_mutex、检查 Property Ops State；执行编译、单元测试及可用的 ASan/UBSan/TSan。

### 1.8 验收测试

| 类别 | 必须验证 |
|---|---|
| Builder | move-only；移动后旧子 Builder 正常提交；销毁/替换后拒绝；成功消费；重复 Freeze/Commit 拒绝；未提交子 Builder 不阻塞 |
| Freeze | 空 Registry 成功；缺基类失败后补充重试；继承循环、字段冲突、身份冲突拒绝；分配失败/异常保持原记录及索引；最终发布无异常 |
| 登记 | 两索引及记录原子更新；Native 幂等及升级；Registered 不被降级；nil GUID 不索引 |
| 发现 | 正式类型、显式 Native、直接字段可查；递归 Capability 关联类型可查（见第 6 章）；空 Registry 无隐式标量索引；模板解析不改变索引 |
| Context | 空 Registry 原生能力可用；运行时查询无效；关联类型传播；重新关联保持地址及权限；跨 Registry Bind 拒绝 |
| 继承 | 多层继承、ID/名称查询同一记录、正确基类地址调整、字段地址稳定 |
| Range | 包含枚举、排除仅 Known、空 Range；Range/Iterator/元素独立保活；Forward Iterator Concept |
| 生命周期 | Metadata 析构、无自身强引用环、无外部可变别名、模块寿命约束 |
| 并发 | 不同 Registry 并行构建、冻结后并发查询无数据竞争、无内部查询锁 |

### 1.9 范围与待验证事项

不实现热更新、注销、Overlay/Snapshot、模块级事务、动态脚本存储、提前性能优化。已撤销三状态设计、独占 Metadata、独立构建索引、唯一 Entry 集合、纯借用 Range 和强制类型排序；freeze_plan 明确保留。

本文代码为实现草案，未编译验证。需检查实际 Property Ops State 用途、Freeze 外部回调路径、result 无异常构造、索引回滚、现有类型身份规则、旧遍历调用方及省略 Registry 的调用点。内部辅助函数命名与文件拆分由实现决定。D10 负责身份细节，D13 负责性能。

## 2. 值访问与权限

### 2.1 职责与权限

-   `instance` / `const_instance`：借用活对象；不拥有业务值，关联 Type 保活 Registry。
-   `any`：move-only 的类型擦除值载体，可拥有或借用。
-   `value_ref` / `const_value_ref`：逻辑位置，支持直接访问及代理写回；开放 Locator 协议见第 5 章。
-   统一 `access_mode { read_only, read_write }`；借用句柄浅层 const，Any 的 const 访问只提供只读借用。允许显式降级，不允许升级。

### 2.2 Instance

``` cpp
template<access_mode A>
class basic_instance {
    using pointer = access_pointer_t<void, A>;
    meta::type type_;
    pointer data_{};
public:
    static constexpr access_mode access() noexcept { return A; }
    bool valid() const noexcept;
    explicit operator bool() const noexcept;
    meta::type type() const;
    const registry_ref& registry() const;
    pointer data() const noexcept;
    template<class T> access_pointer_t<T, A> try_cast() const noexcept;
    template<class T> const T* try_cast_const() const noexcept;
    const_instance as_const() const noexcept;
    // 以下仅 read_write 开放：
    error assign(const const_instance&) const;
    error move_from(const instance&) const;
};
```

以上为受影响 API 摘要，保留原有 from_object、object_data、capability 等接口；原类别限制改为实际原生操作、对象能力及权限检查，具体 object_data/from_object 契约留 D11。写接口须通过约束仅对 read_write 开放。try_cast 精确匹配原生身份，不执行转换。try_cast_const 复用 as_const().try_cast`<T>`{=html}()。内部 read_write 使用 void*，read_only 使用 const void*，避免无必要的 const_cast。

`view(r,T&)` 与 `view(T&)` 只接受左值，按 T 的 const 性推导权限，排除与 D01 Instance 重新关联重载冲突的类型。临时 Instance 可以借出业务对象地址，因为句柄不拥有业务值；调用者仍须保证对象寿命。

### 2.3 Any

保留 empty、inline_owned、heap_owned、borrowed、const_borrowed 五种模式。32 字节、max_align_t 对齐 SBO；仅当大小、对齐及无异常重定位均满足时内联，否则对齐堆分配。移动内联值重定位，堆值转移地址，源清空。不可移动但可直接构造的类型可使用 Heap。原生类型操作不支持时使用空槽，不因此拒绝反射整个类型。

``` cpp
class any {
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
    static result<any> generate(const registry_ref&, F&&);
    static any borrow(const instance&);
    static any borrow(const const_instance&);
    static result<any> materialize(const const_instance&);
    result<any> clone() const;
    meta::type type() const;
    const registry_ref& registry() const;
    bool valid() const noexcept;
    bool owns_value() const;
    access_mode access() const;
    any_storage_kind storage_kind() const;
    bool borrowable();
    bool borrowable() const;
    bool const_borrowable() const;
    instance try_borrow() & noexcept;
    const_instance try_borrow() const & noexcept;
    const_instance try_borrow_const() const & noexcept;
    instance try_borrow() && = delete;
    const_instance try_borrow() const && = delete;
    const_instance try_borrow_const() const && = delete;
    template<class T> T* try_cast() & noexcept;
    template<class T> const T* try_cast() const & noexcept;
    template<class T> const T* try_cast_const() const & noexcept;
    template<class T> T* try_cast() && = delete;
    template<class T> const T* try_cast() const && = delete;
    template<class T> const T* try_cast_const() const && = delete;
    void reset() noexcept;
};
```

删除 is_mutable()；使用 valid() 与 access() 判断。空 Any 的 access() 不代表有效权限。非 const Any 若实际为只读借用，try_borrow() 返回无效 Instance，不自动降级；try_borrow_const() 可取得只读借用。禁止 Instance 隐式转换为 Any。

#### 2.3.1 显式复制

borrow 继承来源权限，不复制值；materialize 按原生 T 的复制构造创建拥有值；clone 保留公共 API，内部复用 materialize：

``` cpp
result<any> any::clone() const {
    return materialize(try_borrow_const());
}
```

复制结果始终拥有、可写，并保留 Registry Context。复制遵循 T 的语义，不承诺递归深拷贝；空源或不支持复制返回错误。不得隐式移动或通过 Value / Representation 绕过复制限制。`any b = a` 仍编译失败，显式 clone 返回 result`<any>`{=html}。

#### 2.3.2 生命周期

Any 的 reset、析构、移动构造、移动赋值后不保证此前借出的地址或 Instance 有效，不区分 SBO/Heap/Borrowed。普通读取和不结束对象寿命的原地修改不使借用失效。外部宿主和容器元素地址遵循原生失效规则。valid 只检查句柄结构，不检测悬空。不引入 Lifetime Token 或自动失效检测。

### 2.4 原生操作与转换边界

assign 仅原生复制赋值，move_from 仅原生移动赋值，均操作已构造对象，检查实际原生操作及权限，不依赖全局类别。原生类型不匹配直接失败。删除 read_value / write_value；禁止原生赋值隐式回退到 Scalar、Value 或 Representation。

Value Ref 保留 set(const_instance)，新增严格原生类型 get<T>() / set<T>()；跨标量转换使用 scalar_convert，DOM 转换由 Serialization 负责。Any 通过借出的 Instance 操作，不增加大量转发 API。Property 的 set 仍为原生写入。

保留 type_ops 的 default_construct、copy_construct、destroy、relocate_nothrow、copy_assign、move_assign 空槽机制；不增加 move_construct 或 materialize_move。destroy 和 relocate_nothrow 必须无异常。验证 vector\<unique_ptr`<T>`{=html}\> 等容器的复制 Traits 是否错误报告可复制；必要时再调整原生操作生成策略。

### 2.5 API 一致性

Instance 和 Value Ref 增加静态 access()；Any 和 Property 补齐 registry()；Property 补齐 valid()；Instance 增加 try_cast_const`<T>`{=html}()。保留 type() 命名。Property 的 borrowable`<A>`{=html}() 保留模板参数；Value Ref 的 borrowable() 按 A 查询。readable、writable、borrowable、const_borrowable 含义独立。try_borrow / try_cast 传播静态访问权限，\_const 显式降级；Any 的运行时权限不得突破静态返回类型。

### 2.6 错误与异常

  场景                       契约
  -------------------------- ---------------------------------
  普通查询未找到             无效句柄或 nullptr
  可预期操作失败             error / result`<T>`{=html}
  Range 越界、解引用 end     调用契约错误，Debug assert
  容器运行时位置越界         检查并返回错误
  原生构造、复制、赋值异常   原样传播，不统一捕获
  构造失败                   RAII 释放存储，不析构未构造对象
  原生赋值异常               遵循 T 的异常安全语义

错误码优先复用现有定义（无效输入、类型不匹配、不支持、只读、越界、无效状态等），不要求新增同名枚举。支持禁用异常的构建，不模拟异常，也不保证 OOM 转换为 error。noexcept 仅用于底层确实无异常的查询、借用、降级、Any 移动和清理；构造、复制、赋值、Value 转换和 Getter/Setter 不默认 noexcept。

### 2.7 迁移与验收

1.  调整 Instance 指针及 view 左值约束；补齐权限查询。
2.  检查 Any 右值删除重载、clone 复用及构造清理；保留现有存储布局。
3.  按意图迁移旧 Value/Scalar 调用至 Serialization、scalar_convert 或精确原生 set；检查原生赋值无隐式回退。
4.  删除 is_mutable，补齐 API；验证原生操作 Traits、异常及无异常构建。

验收：编译期验证 Any 不可复制且无异常移动、只读句柄不可写、临时 Any 不可借用、临时业务对象不可 view；运行期验证 clone 对三种有效所有权/权限状态均返回拥有值、不可复制类型失败、不可移动类型 Heap 构造、Registry Context 保留、类型不匹配不转换、构造异常无泄漏。使用 ASan/UBSan（适用平台）。不通过访问悬空指针来测试失效契约。

待源码确认：实际签名及 noexcept、现有错误码、容器 Traits、generate 对不可移动类型的构造支持、各调用点迁移。本文代码为接口草案，未编译验证。

## 3. 属性写回

### 3.1 目标与边界

统一普通成员、引用 Getter、值 Getter/Setter、容器代理位置的读改写语义。保留 Value Ref 作为逻辑位置，不引入 Edit Session、Transaction、Commit Handle、自动回滚或独立写回栈。Editor Undo/Redo 由上层负责。开放 Value Ref 存储协议见第 5 章，路径格式与稳定身份留 D08。

### 3.2 Value Ref API

``` cpp
template<access_mode A>
class basic_value_ref {
public:
    static constexpr access_mode access() noexcept { return A; }
    bool readable() const;
    bool writable() const;
    bool borrowable() const;
    bool const_borrowable() const;
    result<any> get() const;
    result<any> copy() const;
    template<class T> result<T> get() const;
    basic_instance<A> try_borrow() const;
    const_instance try_borrow_const() const;
    // 以下仅 read_write 开放：
    error set(const const_instance&) const;
    template<class T> error set(const T&) const;
    template<class F> result<void> modify(F&& edit) const;
    template<class F> result<void> modify_copy(F&& edit) const;
};
```

保留其余现有接口。get 优先只读借用，否则物化；copy 始终返回拥有值，已有拥有结果直接复用，否则复制。拥有结果的修改不自动提交到原位置。set 检查类型、Context、权限和位置有效性；模板 get/set 严格匹配原生类型；get 返回拥有值，受构造能力限制；set 复用正式写入。

### 3.3 Getter / Setter 与借用权限

  属性形式                     可读   可写   只读借用   可写借用
  ---------------------------- ------ ------ ---------- ----------
  普通可写成员                 是     是     是         是
  const 成员                   是     否     是         否
  值 Getter                    是     否     否         否
  值 Getter + Setter           是     是     否         否
  const 引用 Getter + Setter   是     是     是         否
  可写引用 Getter + Setter     是     是     是         默认否
  仅 Setter                    否     是     否         否

表中借用能力以 Getter 签名、宿主权限和地址稳定性满足要求为前提。无 Setter 的可写引用 Getter 默认允许可写借用。存在 Setter 时默认禁止可写借用；保留 allow_mutable_borrow 显式授权，不能把 const 引用变成可写引用。注册者负责绕过 Setter 的业务安全（Dirty Flag、Validation、Notification）。

set 始终优先调用已注册 Setter；scalar_convert 通过构造候选值及正式 set 提交。try_borrow 可以在显式授权时绕过 Setter；modify 优先直接借用；modify_copy 始终通过 set 写回。

### 3.4 modify 与 modify_copy

  --------------------------------------------------------------------------------------------------------------
  操作                                行为
  ----------------------------------- --------------------------------------------------------------------------
  modify                              检查可写；可写借用成功则直接执行回调，否则取得拥有候选、编辑、成功后 set

  modify_copy                         检查可写；始终取得拥有候选、编辑、成功后 set
  --------------------------------------------------------------------------------------------------------------

示意算法（错误适配、回调签名沿用现有实现）：

``` cpp
// modify_copy 的逻辑
if (!writable()) return write_error;
auto candidate = copy();
if (!candidate) return candidate.error();
auto edited = invoke_edit(edit, candidate->try_borrow());
if (!edited) return edited.error();
return set(candidate->try_borrow_const());
```

modify 在上述候选路径前尝试可写借用。回调支持现有 void/error 等形式，具体适配按源码验证。候选借用仅在候选存活期间有效，不应逃逸回调。只写属性可以 set，但不能从该位置开始读改写。不可复制类型可在直接借用或 Getter 能直接产生拥有候选时编辑；不要求所有属性可复制。

### 3.5 失败保证

  ---------------------------------------------------------------------------
  情况                                    保证
  --------------------------------------- -----------------------------------
  Meta 参数检查失败                       不修改宿主

  Setter / property_ops::write 返回错误   目标属性原值不变，由实现者保证

  Setter 或普通成员赋值抛异常             遵循原生 C++ 异常安全语义

  modify 直接编辑失败                     已发生修改可能可见

  modify_copy 或候选编辑失败              不执行最终 set

  最终 set 失败                           遵循正式写入协议的失败保证
  ---------------------------------------------------------------------------

不保证整个宿主或外部副作用回滚。候选复制遵循原生 T 的语义，共享引用目标仍可能被修改。Meta 不自动备份，不自动回滚，不捕获并转换原生异常。

read_construct 的目标必须是未初始化存储：成功时恰好构造一个有效 T；返回错误或抛异常时保持未构造状态。write 在调用期间借用输入，不取得输入所有权。D01 的 property_ops::state 仅在确认无实际用途后删除；本阶段不新增 Property Binding。

### 3.6 嵌套 Getter / Setter

例如 game_object.transform.position.x，中间 Getter 按值返回时，先保活 transform 候选，再保活 position 候选，修改 x 后从内向外调用 Setter。

write_path 递归复用 modify，不维护另一套提交逻辑：

``` cpp
// 算法示意；入口须检查空路径并适配 result<void>/error。
error write_path_impl(instance host, path_view path,
                      const_instance input) {
    auto location = resolve_step(host, path.front());
    if (!location) return location.error();
    if (path.size() == 1) return location->set(input);
    return location->modify([&](instance child) -> error {
        return write_path_impl(child, path.subspan(1), input);
    });
}
```

最内层使用 set；中间层由 modify 保活候选并负责写回。内层失败时不执行尚未发生的外层 Setter；已发生的直接修改不回滚。read_path 在递归期间保活中间 Getter 值；resolve_path 仅在中间节点可借用且权限满足时返回位置，不能返回指向已销毁候选的 Value Ref。长期定位保存宿主身份与路径。不新增 write_path_copy。

### 3.7 迁移与验收

-   检查 Getter/Setter 注册模型的默认可写借用规则及显式授权。
-   保留 modify/modify_copy，集中候选准备和写回逻辑；write_path 改为递归复用 modify。
-   按 D02 迁移 Value 写入命名，保持原生 set；检查 read_construct 的 RAII 生命周期契约。
-   测试普通成员直接修改、值 Getter 写回、const 引用 Getter 写回、可写引用 Getter 默认不绕过 Setter、显式授权绕过、set 仍调用 Setter、仅 Setter 完整写入、vector`<bool>`{=html} 代理写回及缩容后失败。
-   测试回调失败时直接修改可见、候选路径不调用 Setter；Setter 返回错误保持目标原值；异常传播与未构造存储清理；共享引用不承诺深拷贝回滚。
-   测试多层 Getter 从内向外写回、内层失败不调用外层 Setter、resolve_path 拒绝不可借用中间层、read_path 保活中间候选。

待源码验证：回调返回类型适配、现有 Setter 模型的错误保证、scalar_convert 的正式写入实现、路径递归复用可行性。示意代码未编译；D04/D08 最终设计见第 5、11 章。

## 5. 开放 Value Ref

### 5.1 目标

消除 basic_value_ref 对 property_ops、sequence_ops 的直接分支依赖。以开放 Locator Model 适配既有协议，不新增 Capability Contract、虚基类或 Registry。保留 D02/D03 公共行为。Value Ref 拥有定位信息，借用业务对象；不负责宿主结构修改。

### 5.2 协议与布局

```cpp
struct value_ref_ops {
    const value_ref_ops* readonly_ops;
    bool (*available)(const void*);
    bool (*readable)(const void*);
    bool (*writable)(const void*);
    bool (*const_borrowable)(const void*);
    bool (*borrowable)(const void*);
    const void* (*const_borrow)(const void*);
    void* (*borrow)(const void*);
    error (*read_construct)(const void*, void*);
    error (*write)(const void*, const void*);
};
template<access_mode A> class basic_value_ref {
    using locator_storage = erased_storage<32, alignof(std::max_align_t),
        storage_copy_mode::copyable, storage_heap_mode::enabled>;
    meta::type type_;
    const value_ref_ops* ops_{};
    locator_storage locator_;
public:
    // 保留 D02/D03 API
    bool available() const;
    template<class L, class... Args>
    static result<basic_value_ref> make_locator(meta::type type,
        const basic_instance<A>& host, Args&&... args);
    const_value_ref as_const() const &;
    const_value_ref as_const() && noexcept;
};
```

Locator 自身为 Model，按需提供 const 成员方法；value_ref_ops_of<L,A>() 通过 requires 生成静态表。只读表不暴露写入或可写借用，readonly_ops 指向同 Model 的只读表（只读表可指向自身）。Locator 类型不区分权限；构造入口从权限匹配的 host 传递宿主地址，自动绑定类型与表，不公开任意 Ops/Storage 拼装。校验宿主、目标类型及 Registry Context；自定义 Model 是受信任代码，不能防止其主动违反契约。具体构造签名和权限传递需实现验证。

### 5.3 查询及操作契约

valid 仅结构有效；available 检查动态位置，缺省 available 回调表示无需动态检查。readable/writable/borrowable/const_borrowable 同时受结构、位置、权限及操作支持约束。动态查询缺省时由对应操作推导：读取来自只读借用或 read_construct，正式写入来自 write 而非 borrow。动态查询不能使空操作槽变得可调用。查询不执行 Getter，不构造临时值。实际访问重新检查位置及能力，不承诺并发安全。read_construct 成功构造、错误或异常未构造；write 返回错误保留目标属性原值，异常遵循原生语义。所有可选函数必须检查后调用。

### 5.4 内置适配器

| Locator | 数据 | 适配协议 |
|---|---|---|
| Direct | host + type_ops | 原生借用及 copy_assign |
| Property | 调整后的 host + property_ops | Getter、Setter、动态借用授权 |
| Sequence | host + sequence_ops + index | size、const_at/at、read_construct、write |

Direct 可通过只读借用复制，不必提供 read_construct；不可复制赋值时 writable 为 false，仍可允许可写借用。Property bind 在构造前完成基类地址调整，保留 state 参数直至源码确认可删除；存在 Setter 默认禁止可写借用，显式授权才可绕过，set 始终走正式写入。Sequence 每次按 index 重新定位；原 sequence_ops::read_construct 返回 void，适配器成功时返回 Core success，异常传播。代理元素通过 read_construct/write。Locator 不重复持有 Registry。

### 5.5 未来位置验证

Associative 默认拥有 Key 并重新查找，删除后不可用、同 Key 恢复后可用；Optional 固定内部位置，可空；Variant 固定 alternative index 和目标类型，不随活动分支改变。位置可暂时不可用并恢复。set 不插入元素、不 emplace Optional、不切换 Variant。Key 类型擦除、Sequence Identity 与路径身份见 D08（第 11 章）；其余 Capability Ops 待细化。

### 5.6 高层 API

get 优先只读借用，否则 read_owned 通过 read_construct 直接构造 Any；copy 复用 get，已有拥有值直接移动，否则 clone。set 校验结构、位置、类型、Registry、权限及写入能力后调用 write，无隐式转换。模板 get/set 遵循 D07 精确原生类型契约；不依赖 Scalar 或 DOM。

modify 优先可写借用并执行回调，不提前要求 writable；否则 modify_copy。modify_copy 先检查正式写入能力，copy 取得拥有候选值，执行回调，成功才 set 写回。统一 invoke_edit 适配回调结果；具体 error/result 适配待核实。无自动回滚；write_path 继续递归复用 modify，内向外提交。动态失败须传播，不将失败误当成支持能力缺失。

### 5.7 所有权、复制与失效

Value Ref 独占 Locator、共享 Registry、借用宿主。复制复制定位信息而非业务值，可分配并抛异常；移动 noexcept 且源为空。as_const 左值复制 Locator，右值移动 Locator，均切换只读表。借用返回的对象地址不得依赖 Locator 自身存储；缓存计算值必须通过 read_construct 返回拥有值。允许右值 Value Ref 借用。销毁或移动 Locator 不影响已借用业务地址；容器重分配可能使 Instance 失效，但 Index/Key Locator 可重新定位。宿主销毁后两者均不可使用；valid/available 不检测宿主寿命。不引入 token、generation 或自动悬空检测。

### 5.8 Any 集成

Any 使用 union 复用 erased_storage<32>（move_only、heap enabled）与 void*/const void* 借用地址，内部 empty/owned/borrowed/const_borrowed 四态；Storage 内部区分 inline/heap，因此逻辑上仍有五种情况。原始公共 storage_kind 将两种拥有模式统一为 owned，不改变该 API。Any 保持 move-only、显式 clone、右值借用禁止及 D02 权限规则。reset 先析构活跃 Storage 再释放 type context；构造失败正确清理 union 活跃成员，移动后源为空。make 使用 emplace，generate 使用 construct 和 `::new (dst) T(factory())` 保证复制消除，materialize 通过原生 copy_construct，clone 复用 materialize，borrow 不构造 Storage。type_ops 组合 storage_ops，其他字段保持原职责。

### 5.9 文件与迁移

建议 core/storage_ops.hpp、core/erased_storage.hpp；meta/any.hpp、instance.hpp、value_ref.hpp；meta/detail/type_ops.hpp、property_ops.hpp、value_ref_ops.hpp、locator/{direct,property,sequence}_locator.hpp。先完成 Core 与独立测试，再迁移 type_ops/Any，随后开放协议、内置适配器及高层操作，最后回归与跨平台测试。未来 Locator 文件按需增加。

### 5.10 验收与待验证

- Any 四态切换、五种逻辑存储情况、不可移动工厂值、失败清理、公共 storage_kind 兼容。
- Locator 复制/移动/析构、复杂 Key、只读表、权限降级、非法上下文拒绝、自定义 Model 无需修改核心。
- Property Setter/Dirty Flag、动态借用能力、代理 Sequence、位置失效与恢复、借用独立于 Locator 生命周期。
- get/copy/set/modify/modify_copy、嵌套路径写回、异常及错误回归。
- x64/ARM64/WASM32 布局、32 字节 SBO、复制成本与堆分配；不预设尺寸优化成功。

实际源码未核实，示意 API 尚未编译。尤其需验证 Core 错误映射、Model 权限构造、移动与复制赋值保持 Registry/Locator 生命周期顺序、操作表静态寿命及 traits 假阳性。原基线文档不修改。

## 6. Capability Discovery（D05）

### 6.1 分类与统一装配

保留 Contract、Traits/Model、Binding、Facade、View 及编译期装配机制。只生成统一静态能力条目，不生成全局类别。不同 Contract 可共存，重复 Contract 编译期拒绝。Object/Enumeration 暂保留专用元数据入口，D11 再审视。原生客观 traits（如 is_enum）保留。
```cpp
using type_visitor = function_ref<error(const type_ops&)>;
struct capability_entry {
    type_id contract;
    const void* binding;
    error (*visit_related_types)(const void*, type_visitor);
};
struct capability_record {
    capability_entry entry;
    std::shared_ptr<const void> owner;
};
struct type_ops { // 相关字段示意，非完整声明
    type_id id;
    gneiss::guid guid;
    bool empty;
    storage_ops storage;
    std::span<const capability_entry> capabilities;
    // default_construct / copy_assign / move_assign 等原生操作保留
};
```

删除 type_category、category_ops、value_ops、value_traits、scalar/representation 专用槽及 query_static_capability 函数指针。静态数组由模板生成，静态存储期、无运行时分配；顺序查找。Object/Enumeration 不强行纳入开放数组。所有翻译单元必须看到一致的适配声明。消费者自行选择能力；结构能力共存不构成注册错误。

### 6.2 Registry Binding 与选择规则

独立 `type_record.capabilities`（vector<capability_record>），通用 extensions 不再承载 capability_extension<C>。owner 保活不可变 Binding，entry.binding 指向同一 Payload；不引入 Hash Index。Facade/View 持有已选择 Binding 并保活 Registry，不重复查找。静态 Binding 具有静态寿命。

| 操作 | 规则 |
|---|---|
| 新开放 Contract | 允许登记 |
| 已有静态 Contract | 仅允许配置 Data，复用静态 Ops |
| 替换/禁用静态 Ops | 禁止 |
| 重复 Registry Contract | 拒绝 |
| Registry 新增结构能力 | 允许，遵循 Contract 校验及重复检查 |
| Data 配置 | 完整替换，不隐式合并 |

注册 API 草案：`builder.capability<C>(binding)` 新增能力；`builder.configure_capability<C>(data)` 配置静态能力。后者查找静态 Binding、复用 Ops、验证 Data、构造完整 Registry Binding。实际 binding<C> 按值保存 ops 和 data，复用 Ops 不要求改为指针，D09 决定布局与 Data 验证细节。Commit 原子提交，失败不部分发布；Freeze 后不可变。

查询：Object/Enumeration 专用入口；其余先查 Registry，再查 Static，缺失返回无效 Facade。无上下文原生查询仅走 Static；bind 检查类型、Registry、权限。查询无分配、无锁、无临时 Binding。

### 6.3 关联类型发现

Contract 可选实现 `static error visit_related_types(const binding<C>&, type_visitor)`，模板生成 capability_entry 的擦除回调。无关联类型则回调为空。只枚举直接关联的 type_ops，不递归、不修改 Registry、不构造业务对象、不发现运行时动态派生类型。

| Contract | 关联类型 |
|---|---|
| sequence | 元素 |
| associative | 键（模型提供时）、值 |
| optional | 内部值 |
| reference | 声明目标 |
| variant | 全部候选 |
| representation | 可静态确定的表示类型 |
| 自定义 | Contract 声明的直接关联 |

枚举最终 Binding：先枚举 Registry 条目，再枚举没有被 Registry 同 Contract 替代的静态条目。不得同时枚举被覆盖的默认 Data。function_ref 是否已有 Core 实现待核实；回调同步借用，不保存 visitor。

### 6.4 Freeze 工作队列

复用 D01 freeze_plan；初始队列包含所有正式注册和显式 Known Native 类型。每个初始类型必须处理一次，即使已经存在于临时索引。处理直接字段及最终 Binding 的关联类型；新类型先检查 Native/GUID 身份冲突，再加入临时索引和队列；已发现的同一类型不重复入队。nil GUID 不索引。直到队列为空。发现仅增加 Known Type，不自动注册元数据。继承验证及属性索引准备仍按 D01 执行。

```text
prepare:
  copy existing indexes
  enqueue all initial native entries
  while queue not empty:
    take next type
    discover declared field types (if registered)
    visit effective capability entries
    validate identity and enqueue newly discovered types
  validate effective representation chains (reject cycles)
  prepare inherited property indexes
commit:
  noexcept swap prepared indexes and property indexes
  publish frozen state
```

循环如 node → vector<shared_ptr<node>> → shared_ptr<node> → node 由临时 Native Index 去重终止。冲突、回调错误或异常不发布临时数据，Builder 保留可重试。无永久依赖图、无冻结后延迟写入。回调不得重入构建环境。

### 6.5 验收

- 静态内置与开放能力统一查询；重复 Contract 编译失败；不同结构能力与 representation 共存。
- 两个 Registry 配置不同 Data，静态 Ops 语义不变；非法替换、重复登记原子拒绝。
- 默认 Binding 与配置 Binding 的关联类型不同，发现仅使用最终 Binding。
- 多层容器、Variant 所有候选、循环引用、显式 Known 根、GUID 冲突、失败后重试。
- 无 Registry 原生查询、跨 Registry bind 拒绝、冻结后并发只读。
- 静态初始化、跨翻译单元一致性、数组布局与查询成本实测。

### 10.1 职责与迁移总则

Meta 不依赖 Core Value。删除 value_ops/value_traits、Instance/Value Ref 的 read_value/write_value 及旧 DOM 转换入口（Property 如有同类入口亦迁移）。精确原生赋值、Scalar Conversion、Representation 三者独立，不隐式回退。无全局 type_category；不同能力可共存。普通 JSON 直接遍历能力；Capture/Apply/Restore 由 Serialization 负责递归 DOM 转换。D07-01 至 D07-24 的中间 Atomic 方案已被本章 Scalar 方案覆盖。

### 10.2 Scalar Contract、Traits 与 Model

```cpp
enum class scalar_kind : uint8_t {
    boolean, signed_integer, unsigned_integer, float32, float64, string
};
enum class numeric_conversion_policy : uint8_t {
    lossless, allow_precision_loss
}; // Core 定义

template<class T> struct scalar_access_ops {
    result<T> (*read)(const void*);
    error (*write)(void*, const T&, numeric_conversion_policy);
    error (*construct)(void*, const T&, numeric_conversion_policy);
};
using scalar_ops = std::variant<
    scalar_access_ops<bool>, scalar_access_ops<int64_t>,
    scalar_access_ops<uint64_t>, scalar_access_ops<float>,
    scalar_access_ops<double>, scalar_access_ops<std::string_view>>;
```

封闭 Kind、开放 scalar_traits<T>，统一编译期 Kind/标准类型双向映射。Ops 按值保存于共享静态 Binding，不另存 Kind，不使用 void* 擦除 Ops，不构造 scalar_value 中间对象。get_if 严格匹配，visit 使用 std::visit。read/write/construct 独立可空；read 必须无损表达原生数值，否则返回错误。Model 检测 Traits、适配普通值与 result<T>，生成擦除回调；write/construct 支持带或不带 Policy 的 Traits 签名，不带 Policy 必须始终无损。Bool/String 忽略数值 Policy。标准整数/浮点由通用 Traits 生成；超出标准访问类型可表达范围的类型不默认适配。Scalar 无 Registry 专属 Data 配置需求。

```cpp
class scalar_facade {
public:
    scalar_kind kind() const;
    bool readable() const;
    bool writable() const;
    bool constructible() const;
    template<class T> result<any> construct(const T&,
        numeric_conversion_policy = numeric_conversion_policy::lossless) const;
};
template<access_mode A> class basic_scalar_view {
public:
    scalar_kind kind() const;
    bool readable() const;
    bool writable() const;
    template<class T> result<T> read() const;
    template<class T> error write(const T&,
        numeric_conversion_policy = numeric_conversion_policy::lossless) const
        requires (A == access_mode::read_write);
    template<class F> error visit(F&&) const;
};
```

所有模板访问严格匹配标准类型，不跨 Kind；Policy 只控制标准标量到原生目标的精度。View 的 writable 受权限约束。Facade 构造直接使用 D04 Erased Storage，不要求默认构造、复制或移动；成功时对象已构造，错误或异常时无活对象。write 返回错误时目标值不变，异常遵循原生语义。无默认构造+write 或 construct+assign 隐式回退。visit 的回调返回适配（void/error 等）仍待实现验证；读取失败不调用回调。

### 10.3 字符串与分配器

标准访问类型为 std::string_view，借用原生字符缓冲区，不得指向临时格式化结果；需生成字符串的类型使用 Representation。默认偏特化 std::basic_string<char, std::char_traits<char>, Allocator>，覆盖 std::string、std::pmr::string 及别名。read 返回 data/size；write 使用目标自身 allocator；construct 在 allocator 可默认构造且实际构造表达式有效时直接 placement construct，PMR 默认使用 get_default_resource()。自定义字符串可特化 Traits。std::string_view 默认只读，不提供可能产生悬空借用的构造或写入。字符串视图不能逃逸其宿主寿命；从 getter 的拥有 Any 读取时尤其注意。自引用写入需测试。

内存架构独立待决，不提前引入 allocator 参数或 Construction Context。Any 对象存储与对象内部 allocator 是两层独立分配；未来统一调整构造协议。Registry、Value Payload 暂无专用 allocator 要求。

### 10.5 Scalar Conversion

```cpp
namespace gneiss::meta {
error scalar_convert(const_instance source, instance target,
    numeric_conversion_policy = numeric_conversion_policy::lossless);
result<any> scalar_convert(const_instance source, meta::type target,
    numeric_conversion_policy = numeric_conversion_policy::lossless);
error scalar_convert(const_instance source, const value_ref& target,
    numeric_conversion_policy = numeric_conversion_policy::lossless);
}
```

共享 Read → Convert → Write/Construct 流程；同 Kind Bool/String 直接传递。Policy 同时作用于标准标量之间和标准标量到原生目标的转换；lossless 每阶段无损，allow_precision_loss 接受二次舍入（double→float→half），不保证与直接原生转换一致。源读取失败或转换失败不写目标。检查句柄、能力、权限及相关 Context 约束；跨 Registry 的具体转换许可尚未明确，不隐式重关联。

Value Ref 重载先检查 valid/available/writable，按目标 type 构造拥有 Any，再以 const_instance 调用正式 set；不读旧值，支持只写属性，不绕过 Setter，不自动回退 modify。仅支持 write 而无 construct 的类型不能使用该重载，可显式 ref.modify 调用 Instance 重载。候选不可移动不代表 Setter 必然支持写入；最终受正式写入协议约束。长字符串额外分配和复制纳入 D13。模板 get<T>/set<T> 只匹配原生类型，get 返回拥有值，不能借此执行 Scalar 转换；不可移动类型使用 Any 接口。模板约束与重载消歧待验证。

### 10.6 Representation Contract

```cpp
struct representation_ops {
    const type_ops& (*representation_type)();
    error (*encode_construct)(const void* source, void* dst);
    error (*decode_construct)(const void* source, void* dst);
    error (*decode_into)(const void* source, void* target);
};
class representation_facade {
public:
    meta::type representation_type() const;
    bool encodable() const;
    bool decodable() const;
    bool decodable_into() const;
    result<any> encode(const_instance source) const;
    result<any> decode(const_instance source) const;
    error decode_into(const_instance source, instance target) const;
};
```

T↔R 单层原生表示转换，R 可以是任意原生类型及结构，不限 Scalar。encode/decode 返回拥有 Any，直接构造支持不可移动类型，不返回借用；decode_into 独立可选，不自动回退到构造+赋值，Model 可显式提供该适配。错误时 decode_into 目标不变（由实现保证），异常遵循原生语义。检查源/目标类型与 Context，关联类型继承 Registry。无 DOM、持久化标签或同步消费回调。GUID→规范字符串，Vector3→array<float,3> 等为建议适配；Object/Sequence 可同时提供分量访问。Representation 强调数据表示，不是任意业务转换；不增加多目标转换器。

Freeze 在最终 Binding 的静态 Representation 边上检查循环，失败不发布；普通关联类型循环仍合法。运行时 Serialization 检查当前连续 Representation 链与深度，不用全局已访问类型集合拒绝合法递归对象。单次 Facade 操作不递归。

### 10.8 延迟决策与性能

不实现通用 meta::convert、Conversion Registry、cap::conversion 或预留空接口。未来动态调用、脚本、节点系统有需求时独立设计；直接类型对注册、冻结、无自动多级搜索仅为候选方向。内存管理独立议题。

D13 对比十万个 GUID/Vector3 的捕获、恢复、比较、Hash，Scene/Prefab 快照内存、分配次数、吞吐量。比较专用 Kind、通用 Sequence、Packed Sequence；GUID/数学专用 Kind 可按实测恢复，但须显式处理稳定编号、Schema 与迁移，不影响 Scalar 的封闭六类。Packed Sequence 只是候选物理优化，不改变逻辑 Kind。Ops 三函数指针 Variant 在常见 64 位 ABI 估计 32B，Value 节点目标 24–32B，均未实测。

### 10.9 文件、迁移与验收

建议 core/numeric_conversion.hpp、core/value.hpp；meta/scalar_conversion.hpp、meta/capability/{scalar,representation}.hpp、meta/traits/{scalar_traits,representation_traits}.hpp。先 Core 数值边界测试，再 Scalar/Representation Model、Registry Freeze、Value Ref 转换，最后迁移 Serialization/Inspector。删除旧 Atomic 命名、旧分类和 DOM 操作表；原始基线文档不改写为目标实现。

- 数值极限、NaN、Infinity、正负零、下溢、二次舍入、窄精度自定义类型；x64/ARM64/WASM32 验证无 UB。
- Scalar 严格 Kind、只读权限、独立 read/write/construct、不可移动构造、错误不构造/不修改；visit 错误传播。
- std::string/pmr::string/自定义 allocator、嵌入 NUL、自引用写入、借用寿命及默认 resource。
- Value Ref 只写属性、Setter 副作用、失败不提交、无自动回退、精确模板 get/set。
- Representation 单向操作、原地解码、静态循环拒绝、递归对象合法、最终 Binding 发现、能力共存与歧义诊断。
- JSON 回归、DOM 往返、未知 Tag、Binary 内容与 Hash、GUID/数学表示、旧快照迁移。

D07 已确认；所有 API 为目标设计，尚未编译或 Benchmark。D08 已整合见第 11 章，D09–D14 保持待决。

### 11.1 路径数据模型（D08-01/12/13/14）

Core 持有 property_id 及 property_step、index_step、identity_step 公共定义；Value Path 保留 Core key_step（合法 Value Map Key）及 tagged_step（完整 Tag）。Meta 使用独立可复制 property_path，不隐式转换为 Value Path，不依赖 DOM，不保证持久化或通用 Equality/Hash；Core Value Path 支持逻辑 Equality/Hash。原生 Variant index 不是持久化 Alternative ID。

```cpp
namespace meta {
class key_step {
public:
    template<class T> static result<key_step> make(const registry_ref&, T&&);
    static result<key_step> copy(const_instance);
    const_instance key() const noexcept;
private:
    std::shared_ptr<const any> key_;
};
struct optional_value_step {};
struct variant_alternative_step { size_t index; };
using property_path_step = std::variant<gneiss::property_step,
    gneiss::index_step, gneiss::identity_step, meta::key_step,
    optional_value_step, variant_alternative_step>;
using property_path = std::vector<property_path_step>;
}
```

Key 必须拥有原生对象，不接受 Borrowed Any，不暴露可变访问；复制共享 Key，可直接构造不可复制 Key（具体工厂签名待验证）。浅只读不保证深不可变，调用者须保证查找语义稳定。原生容器决定比较规则；精确原生类型及 Registry Context 检查，无 Scalar/Representation 隐式转换。Associative Locator 持有 Key，每次重新查找，不缓存迭代器或元素地址；删除后不可用，重新插入同 Key 可恢复。借出的 Instance 不保证跨结构修改有效。

### 11.2 Meta Path 执行器（D08-12/14）

```cpp
namespace meta {
template<access_mode A> result<basic_value_ref<A>> resolve_path(basic_instance<A>, const property_path&);
result<any> read_path(const_instance, const property_path&);
result<any> copy_path(const_instance, const property_path&);
template<class F> error edit_path(instance, const property_path&, F&&);
error write_path(instance, const property_path&, const_instance);
template<class F> error modify_path(instance, const property_path&, F&&);
// scalar_conversion.hpp
error scalar_convert_path(const_instance source, instance root,
    const property_path&, numeric_conversion_policy = numeric_conversion_policy::lossless);
}
```

统一 resolve_step，按 Object/Sequence/Identity/Associative/Optional/Variant 分派；Optional 为空、Variant 分支不匹配或元素缺失则失败，不创建或切换。Representation 不影响原生访问。Borrow Traversal 要求中间节点按请求权限直接借用，最终可为 Getter/Setter；Read Traversal 保活中间 Any，若最终借用依赖临时宿主须 materialize，无法复制则失败；copy_path 始终拥有。Edit Traversal 递归使用中间 ref.modify，最终回调接收 const value_ref&，同步执行，不允许依赖临时宿主的句柄逃逸。write_path = edit + set；modify_path = edit + modify；scalar_convert_path = edit + scalar_convert(source, ref, policy)，最终完整替换走正式 Setter。无模糊 with_path，无隐式转换、事务或回滚。

空路径表示根：resolve 返回 Direct Locator；read 返回只读借用；copy 返回拥有副本；write 精确原生赋值；modify 直接编辑根。Direct Locator 不可复制赋值时 set 不支持。失败停止未发生的外层写回，已发生的直接修改不回滚；原生异常沿用 RAII。源目标别名与回调寿命待测试。

## 实施与验收
历史完整迁移及测试见 archive/meta-refactoring-design-v0.01.md §7–8、11.10。新增测试：显式构造关系、未注册派生拒绝、重复分支类型、动态类型缺失、工厂错误、候选提交与异常、跨模块 Ops 寿命。旧 Reference 语义由新对象模型替代；其他基线细节仍待 R06–R08 复审。

## R03-03 Object Ref 与 Asset Ref（待确认提案）

已确认 Object Ref 为纯身份值。Asset Ref 是否也仅保存 GUID 尚未确认，当前 Asset 原文不可访问，不能假定现有 `asset::ref<T>` 的实现或替代其协议。候选方案：`asset::ref<T>` 纯持久身份，`asset::handle<T>` 为运行时使用及保活凭证；Asset Manager 负责加载、缓存、异步调度及卸载。Object Handle 非拥有，不阻止 World 销毁；Asset Handle 可参与保活。两者不需要公共基类或通用 Object Store；此处均为待评审方向。

候选 Meta Reference Capability 仅暴露领域、声明目标类型、身份读取/写入（空值与 reset 可由身份约定表达），不负责加载、解析、保活或 Prefab 重映射。示意：

```cpp
enum class reference_kind { object, asset };
struct reference_ops {
    reference_kind kind;
    const type_ops& (*target_type)();
    guid (*get_id)(const void*);
    error (*set_id)(void*, guid);
};
```

Serialization 保存身份，Inspector 按领域选择目标，Dependency Scan 收集 Asset，Prefab 仅重映射适用 Object 身份。单 GUID 是否足以表达 SubAsset、Catalog 等尚未验证；不得冻结此 Ops 或 enum。下一轮 R03-04 先核实 Asset 原文，再评估 Ref/Handle 合并与分离、热重载、依赖加载、保活和业务绑定成本。

修订摘要：补充 R03-03 待确认引用能力；保留 D01–D09 与 R02 基线。
