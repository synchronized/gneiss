<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 反射容器视图

`registration::type<T>().property<&T::member>` 自动识别以下直接成员，不需要单独注册容器类型：

| C++ 类型 | kind / 访问入口 | JSON |
| --- | --- | --- |
| `std::vector<T>`和 `std::array<T, N>` | sequence / as_sequence() | 数组 |
| `std::map<std::string, T>`、`std::unordered_map<std::string, T>` | associative / as_associative() | 对象 |

元素可递归组合为标量、已注册对象或上述容器。std::optional<T> 的规则见[可选值反射](reflection.md#可选值反射)。
读取元素不要求默认构造；vector 扩容、map 插入默认值才要求此能力。
按值返回容器的 getter 可通过绑定位置的 get() 取得拥有值。位序列用 element(index) 读写；set 与非字符串键需另行适配。原生容器也可直接通过 meta::view 借用。

成员 `property::type().kind()` 提供结构类别；`scalar_kind()` 提供标量类别，容器为 invalid。
`object_type` 对借用成员记录实际 C++ 类型 ID。容器没有人为生成的稳定 GUID；
冻结时沿元素操作表检查对象叶子的 GUID 与运行期 ID，漏注册返回 not_found。
递归对象（如 vector<Node>）只检查叶子身份，不在冻结阶段展开无限对象树。

cap::const_sequence_view 与 const_associative_view 的只读和可写版本都支持 size；顺序视图通过 element(index) 返回逻辑位置，at(index) 可借用有地址的元素。两个入口越界均返回 not_found。
序列和关联视图的 `size()` 直接返回 `std::size_t`，空容器返回零；
查询不提供错误分支，调用方仍需保证借用有效并同步访问。
`at`、`find` 和 `keys` 保留越界、缺失或非法键等诊断。

可写顺序视图提供 resize。vector 保留原有前缀、新元素默认构造，缩小时销毁尾部。
array 的 cap::sequence_facade::is_resizable() 为 false，resize 仅接受原长度；JSON 长度必须恰好为 N，包含 N=0。
关联视图通过 keys() 获取排序后的自有键列表，通过 find(key) 获取值实例；键不可通过视图修改。
可写关联视图提供 insert、erase、clear，insert 已存在键时保留原值。

每个容器的视图定义在 `meta/cap/<能力名>.hpp`，原生模板适配器定义在 `meta/cap/<能力名>/model.hpp`。
例如 `meta::cap::sequence_view` 和 `meta::cap::const_sequence_view` 都来自 `sequence.hpp`。
引用视图的保活和写入语义见[引用属性访问](reflection.md#引用属性访问)。

```cpp
auto root = meta::view(registry, std::as_const(object));
auto object_view = root.capability<meta::cap::object>();
if (!object_view) return object_view.error();
auto items = object_view->member("items");
if (!items) return items.error();
auto sequence = items->try_borrow_const().as_sequence();
if (!sequence) return sequence.error();
auto element = sequence->element(0);
if (!element) return element.error();
auto snapshot = element->read_value(); // 仅当元素为标量时成功
```

容器调用 read_value 或标量 assign 返回 unsupported；不隐式复制整个容器。
标量元素沿用属性的有限数值、UTF-8 无 NUL 字符串校验；GUID 值允许 nil，业务身份是否非空由所属类型校验。
结构修改、元素删除 及父对象移动后，必须重新获取受影响的元素视图；
视图不检测悬空地址。视图保留注册表寿命，但不延长容器或元素寿命，调用方负责线程同步。

反射 JSON 缺失非必填容器字段时保留默认值并验证现有对象元素；显式字段替换整个容器内容。
未知对象字段沿用既有忽略规则；关联对象的每个键都是数据，重复键拒绝。
哈希容器按键排序编码，诊断包含索引或 JSON Pointer 转义键，如 `/groups/a~1b/0`。
容器和对象共用 64 层复合值深度限制，标量叶子不额外计层。
对象元素自定义 JSON codec 保持优先。解码失败释放临时根对象，不返回半成品，
但可写视图本身不提供事务回滚，用户回调的外部副作用也不会回滚。

## 操作表与自定义适配

静态 `meta::type_ops` 保存类型身份、赋值操作及一个类别 variant；不再携带全部容器回调。
静态类别表分为 `scalar_ops`、`sequence_ops`、`associative_ops`、`optional_ops`、`variant_ops` 和 `reference_ops`，
容器 Ops 与对应 Contract 同在 `meta/cap/<能力名>/contract.hpp`，标量操作在 `meta/ops/scalar_ops.hpp`。每个 C++ 类型共享静态表，不随对象分配。
ref 表保留共享引用保活和赋值语义；目前只内置适配引擎 `ref<T>`，
不自动接管裸指针、shared_ptr 或 unique_ptr，也不新增动态操作注册中心。

在第一次生成该类型的反射操作表前专门化 `meta::cap::sequence_traits<T>` 或
`meta::cap::associative_traits<T>`；特化应放在所有使用该类型反射的翻译单元可见的同一头文件中。
类型不能同时声明为序列和映射。对象属性、名称与 GUID 仍由 registration 注册。

| traits | 必需成员 | 可选成员 |
| --- | --- | --- |
| cap::sequence_traits | enabled=true、value_type、element、size(const T&)、只读 at 或按值 get | 可写 at 或 set、resize(T&, size_t)、fixed_size=true、replace(T&, const vector<element>&) |
| associative_traits | enabled=true、value_type、element、size(const T&)、keys(const T&)、find(const T&, string_view) | find(T&, string_view)、insert、erase、clear |

size 返回 size_t；keys 返回自有 vector<string>，操作表统一按键排序。at/find 返回 const element*，
可写访问与 insert 返回 element*；find 未找到返回 nullptr。insert 保留已有值，erase 返回是否删除，
resize/clear 返回 void。at/find 须返回真实元素地址。序列代理通过 get(const T&, size_t) 返回精确的 element 值，可写代理通过 set(T&, size_t, const element&) 或相容的按值签名赋值。set 可返回 void、error 或 result<void>；位置写入向上传播拒绝原因。
可选 replace 返回 error：先在临时 vector 中完成解码，再由回调整组校验并替换。
回调必须保证失败不改变原集合。存在 replace 时 JSON 解码优先使用该入口；
类型能力通过 cap::sequence_facade::supports_replacement() 查询，实际替换使用可写序列视图的 replace()，无需开放可写 at 重载或 resize。
component_descriptions 使用此方式拒绝空组件和重复类型，保留多态引用的通用数组格式。
缺少可写回调时，对应可写视图操作返回 unsupported。固定长度序列改变长度返回 invalid_argument；
其他不支持 resize 的序列改变长度返回 unsupported。保持原长度允许作为无操作成功。

```cpp
namespace gneiss::meta::cap {
template<> struct sequence_traits<my_numbers> {
  using value_type = my_numbers;
  static constexpr bool enabled = true;
  using element = float;
  static std::size_t size(const my_numbers& v) { return v.values.size(); }
  static const float* at(const my_numbers& v, std::size_t i) { return &v.values[i]; }
  static float* at(my_numbers& v, std::size_t i) { return &v.values[i]; }
  static void resize(my_numbers& v, std::size_t n) { v.values.resize(n); }
};
}
```

适配器抛出的异常（包括 bad_alloc）通过 instance/容器视图向外传播；预期的越界、缺少能力等仍返回错误。
sequence_traits 可提供 max_size；resize 在调用适配器前拒绝超过此上限的数量，不再将任意 length_error
误判为容量越界。不承诺回滚自定义回调产生的修改。只读适配可用于遍历和编码，不能因此推断其支持解码。
容器结构修改后的借用视图失效规则保持不变。

## 稳定元素地址

`cap::sequence_identity_traits<Sequence>` 是独立的可选适配，提供 `enabled=true` 与
`static guid identity(const element&)`。不会根据成员名自动推测身份，也不为普通 vector 生成 ID。
现有 `vector<game_object_description>` 使用对象 UUID；声明须在首次生成操作表前可见。

视图提供 `has_identity()`、`identity(index)` 与 `find(guid)`；find 每次检查序列身份并线性查找，
空身份或重复身份返回 invalid_argument，目标消失返回 not_found，不回退位置下标。
它不缓存元素指针。结构修改后重新从根解析路径，原借用视图的失效规则仍然适用。
`type::capability<sequence_capability>()` 返回的能力视图提供 `is_fixed_size()` 和 `has_identity()`，可在没有对象实例时检查地址能力。

`resolve_path(root, path)` 支持字段 ID、下标、映射字符串键与元素 GUID。
`resolve_path(root, path, true)` 用于持久化地址，拒绝可变序列的下标步骤；固定长度序列仍允许下标。
路径展示使用 `property_path_text`，其字符串不作为可解析的持久化格式。
Prefab 的目标定位与无身份列表快照规则见[场景文件格式](scene-format.md)。

## Variant 分支反射

`std::variant<T...>` 使用 `type_kind::variant` 和独立 `variant_ops`。
`cap::variant` 提供 alternative_count、alternative(index) 和 names，无需对象实例；
`as_variant()` 返回借用视图，提供 index、value、valueless 和可写时的 select；
可写视图增加 select(index)，默认构造并替换当前分支。同一分支再次 select 也重置内容。
不支持默认构造的分支返回 unsupported，越界返回 invalid_argument。
valueless_by_exception 状态下 index/value 返回 invalid_state；select 可用于恢复。
构造异常直接传播，不承诺恢复旧分支。
切换分支、赋值或移动宿主后，必须重新获取内部视图。

文件标签必须在第一次使用该类型的 Meta 操作前显式配置，在所有使用它的翻译单元保持一致：

```cpp
using choice = std::variant<float, std::string>;
namespace gneiss::meta::cap {
template <> struct variant_case_traits<choice> {
  static constexpr std::array<std::string_view, 2> names{"number", "text"};
};
}
```

names 与 C++ 分支位置一一对应，编译期检查数量、非空和唯一性。
JSON 保存 `{"$kind":"text","$content":"hello"}`，不保存分支下标或编译器类型名。
调整 C++ 分支顺序时同步调整 names，已保存标签不变；同一个 variant 类型的所有属性共用标签。
未配置标签时仍可使用视图，JSON 编解码返回 unsupported。
未知标签、缺失字段及多余包装字段返回 invalid_argument；诊断通过 /$kind 或 /$content 定位。
注册属性冻结时检查所有候选分支；内存视图只在实际访问对象分支时检查注册。
monostate 使用 empty 类型类别，内容保存为 null。
Variant 本身不支持 read_value，须先 value() 取得当前分支。此能力不自动增加编辑器切换控件。

`gneiss::property_step` 显式使用 property/index/key/element 标签；property_id 作为范围受限的 uint32 数值编解码。
`gneiss::value` 使用同一 variant 包装，variant_traits 将访问转交给 payload。
自定义包装类型可提供 value_type、storage_type 与可变/只读 storage()；分支名仍通过 variant_case_traits 配置。

### 修改操作的失败边界

- sequence resize/replace 保留错误：固定长度或容量限制、缺少写能力、初始化回调拒绝都可能失败。
- associative insert/erase/clear 保留错误：键校验、键缺失或适配器不提供修改能力。
- optional reset/ensure 保留错误：适配器可不提供重置或创建能力，非默认可构造元素不能自动创建。
- variant select 保留错误：分支索引非法或分支不可默认构造；index/value 在 valueless 状态返回错误。
- reference reset 的能力是必备的，直接返回 void；清空不销毁其他强引用持有的目标。

这些操作不把分配异常伪装成普通结果码，也不因常见标准容器支持某项操作而要求所有扩展适配器支持。

### 借用视图的读写命名

可写视图使用 `xxx_view`，只读视图使用 `const_xxx_view`，与 `instance / const_instance` 一致。
所有视图提供 `as_const()`，借用同一目标且不复制数据；不提供反向转换。
句柄自身的 `const` 不限制目标写入，目标写权限由视图类型决定。能力对象 `cap::xxx`
不区分读写，绑定实例后保留实例的访问权限。

序列的 is_fixed_size、has_identity、is_resizable 和 supports_replacement 统一从
`cap::sequence` 查询；这些描述类型能力，不代表当前借用允许写入。
