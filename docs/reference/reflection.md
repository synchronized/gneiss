<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Type Registry 与反射元数据

## 当前范围

反射注册与查询使用 `engine/include/gneiss/engine/core/meta/registration.hpp` 和
`registry.hpp` 中的原生接口。Registry 的 C 函数、公共句柄表及 C 元数据缓存已删除。
旧 `reflection.h`、C 属性值布局和转换头已删除；Editor/Runtime 属性命令直接持有原生 `guid`。
IPC 使用 guid::string 的标准带连字符字符串编码 GUID，不传输原生对象布局。

当前支持类型、字段、显式属性访问器和显式单基类登记，内建 Transform 与 Camera 已接入。
类型构造和基类转换通过 object_ops 查询，序列化使用这些能力恢复对象；
不提供通用对象创建服务、注销、解冻、描述替换或动态模块卸载。

## 身份与注册

Meta 的类型与函数统一位于 `gneiss::meta`，不保留旧命名空间别名。
`type_definition.properties` 保存注册描述；查询返回保活注册表的 `type` 和 `property_range`。
数学属性直接使用 `gneiss::math::vector3`、`gneiss::math::quaternion`，不提供属性专用别名。
属性编号与存档、IPC 中既有的 `"field_id"` 格式键保持不变。

文件按职责组织，不新增第二套注册表：

| 文件 | 职责与主要类型 |
| --- | --- |
| `meta/type_types.hpp` | 类型分类与枚举项 |
| `meta/property.hpp` | 属性 ID、内存访问约束、注册描述与借用句柄 |
| `meta/type.hpp` | `type` 查询句柄 |
| `meta/view.hpp` | 从原生左值创建 `instance` 或 `const_instance` |
| `meta/type_definition.hpp` | 注册输入，组合对象能力与不透明扩展元数据 |
| `meta/ops/object_ops.hpp` | 构造、基类指针转换和反射对象转换 |
| `meta/registry_fwd.hpp` | 注册表前置声明与 `registry_ref` 所有者 |
| `meta/registry.hpp` | 创建/注册/冻结、属性访问及能力查询 |
| `meta/registry.cpp` | 唯一注册表的私有存储与实现 |
| `meta/registration.hpp` | C++ Builder 注册入口与模板身份适配 |
| `serialization/builtin_registration.cpp` | 基础值、数学类型及持久化策略的组合注册 |
| `serialization/diagnostic.hpp` | 编解码错误、路径与位置 |
| `serialization/policy.hpp` | 内容编解码、引用表示、对象及校验策略 |
| `serialization/json.hpp` | JSON 文本、字节与对象入口 |

Transform 类型身份直接使用 `math::transform::type_guid`；字段编号仅在数学类型注册处定义，
translation、rotation、scale 分别保持为 1、2、3。调用方从反射属性的 `id()` 获取路径和请求标识。
`guid`、`type_id`、`value` 仍是 Core 基础类型，`type_identity` 仍是 traits 定制点。

`gneiss::guid` 保存 16 字节稳定类型身份，全零无效；`gneiss::type_id` 是进程内类型编号，
不用于反射存档。字段完整身份由稳定 GUID 与非零字段编号组成。名称用于 UTF-8 显示和诊断。
GUID 字节顺序与规范 UUID 文本去掉连字符后的顺序一致，不按主机端序解释。

`property_definition.type_guid` 表示字段值的语义类型，无需事先注册该类型。
`property_access::read_only` 禁止为字段绑定 setter。

`create_registry()` 返回 `registry_ref` 所有者；`register_type` 深拷贝名称和字段描述。
类型自身的稳定身份为 `type_definition.guid`、`type::guid()`；注册输入另有可选的运行期 `type_id`。
重复非空 GUID 或重复非空运行期 ID 的注册返回 `error::invalid_argument`，不覆盖已有记录。
普通 C++ 对象可仅注册运行期 type_id；GUID 与 type_id 不能同时为空。
多个无 GUID 类型通过 type_id 区分，nil GUID 的 resolve 查询返回空句柄。
注册名称不得为空或包含内嵌空字符，必须是合法 UTF-8；重复字段编号或名称也会被拒绝。

注册时一次提交字段描述和绑定；无独立 bind_property 阶段，失败不留下部分类型。
冻结准备阶段按字段编号和名称建立索引，并检查继承关系及直接字段类型。成功后发布全部索引；失败时可保留原 builder，补齐依赖后重新冻结。
`registry_builder::freeze()` 成功时消费 builder。旧入口 `freeze(r)` 在已冻结表上重复调用仍返回成功。
冻结后的运行时身份查询读取 ID 或 GUID 索引。字段按 ID 或名称二分查询。

无静态身份的外部类型可通过 `registration::type<T>().name("名称").guid(id)` 补充身份；
名称由注册器复制持有，再由 commit 深拷贝到注册表。与非空 traits 身份冲突时返回
invalid_argument。注册器只在显式 commit 时提交，重复 commit 返回 invalid_state。
字段仍使用 `.property<&T::member>(property_id, name)`，稳定编号不按字段顺序自动生成。

## 类型句柄查询

普通消费者通过 `resolve` / `resolve<T>` 获取保活注册表的 `meta::type`。
`name()` 借用注册对象名称；空句柄或没有注册名称的类型返回空字符串。
`cap::object::find_property(property_id)` / `cap::object::find_property(name)` 直接返回可判空的属性句柄，
缺少记录或属性时返回空句柄，不复制整份属性列表。
空类型、非对象类型和不存在的属性均返回空属性句柄；需要数据的实际读写操作继续返回错误。
属性句柄可继续查询类型、访问能力或通过 `bind(instance)` 取得属性位置。
名称、属性范围与借用对象寿命分别遵循其所属句柄和实例的约束。

`registered_types(r)` 直接返回 `type_range`，可用于 `for (auto type : registered_types(r))`。正式记录包含枚举类型，遍历顺序未指定。只登记原生身份的类型可按键查询。空句柄、尚未发布的表和没有正式记录的冻结表都产生空范围。
类型与字段范围均满足 C++20 `forward_range` 和 `borrowed_range`。范围、迭代器和取出的句柄分别保活注册表；`it->name()` 的箭头代理只在当前表达式内使用。范围下标必须小于 `size()`。

`resolve(r, source_type)` 用同一原生类型查询目标注册表；传空表可取得纯原生句柄。只有运行时描述的类型只可沿用来源表，跨表或移除上下文返回空类型。
`view(r, source_instance)` 返回相同访问模式的 `result<basic_instance<A>>`，保留对象地址，继续由调用方保活对象。对空实例返回 `invalid_state`，对跨表的纯动态描述返回 `invalid_argument`，即使目标表也登记了相同 GUID。能力配置和关联元素类型随新句柄切换；原视图继续使用原表。
`type::schema_version()` 返回注册版本，无注册版本时为零。
字段查询统一使用 `type.capability<cap::object>().find_property(id/name)`。

## C++ 类型注册

固定类型 GUID 推荐使用编译期字符串：

```cpp
static constexpr guid type_guid =
    guid::literal("00112233-4455-6677-8899-aabbccddeeff");
```

字面量格式错误在编译期拒绝。GUID 必须固定保存，重命名类型不能重新生成；
从字节数组迁移到字符串只改变写法，不改变持久化身份。

`type_identity<T>` 优先读取类内静态 `type_name` 和 `type_guid`，也允许外部特化；
未声明名称时回退到 `type_name<T>`，未声明 GUID 时为空。cv/ref 委托规范化类型。
当前 bool、float、vector3、quaternion 的 traits 提供内建字段原有的稳定 GUID；
普通内存类型可仅有运行期身份；需要持久化动态类型身份时须提供固定 GUID，不能按编译器名称临时生成。

`registration.hpp` 是普通 C++ 类型注册的主要入口，通过 `registration::type<T>()` 使用现有 Registry，
没有第二套运行期状态。动态描述仍可使用 `registry.hpp` 的非模板注册函数。
枚举使用 `registration::enumeration<E>()`；`enum` 是 C++ 关键字，不能作为函数名。
两个入口均可传入独立 `registry_ref`，省略时使用默认注册表，返回的 builder 实现位于 `detail`。
两种 builder 共享 `.name()`、`.guid()`、`.schema_version()`、`.metadata()`、`.extend()` 和 `.commit()`；
类型 builder 提供属性和基类注册，枚举 builder 提供 `.value(name, E)`。
枚举名称和 GUID 可从 traits 提取或显式补充；无名称、无 GUID 的枚举仍可登记显示项。
登记后的枚举类型支持 `type::name/guid/schema_version/extension` 及 `cap::enumeration::entries` 查询，
非空 GUID 可用于 `resolve`，并与普通类型共用唯一性约束。
枚举仍按整数读写，不新增逐枚举项 metadata，也不会自动以显示项约束值域。

调用序列化模板须直接包含 `serialization.hpp`。不保留旧头文件转发层或 get/set 属性入口。
类型具有静态身份时可这样注册：

```cpp
return gneiss::meta::registration::type<math::transform>()
    .schema_version(1)
    .property<&math::transform::translation>(gneiss::property_id{1}, "translation")
    .commit();
```

- `property<&T::member>(id, name)` 自动推导值类别和 GUID，生成直接读写回调。
- `property<Getter, Setter>(id, name)` 接受成员函数或有类型自由函数；getter 接收 const 对象，
  返回原生值或稳定 const 左值引用；setter 接收可变对象和 const 值引用，返回 error 或 void。
- `readonly<Getter>(id, name)` 接受数据成员或 getter，只注册读取能力。
- 默认 schema_version 为 1；字段名称、非零字段 ID 显式提供，不能依赖注册顺序。
- builder 拥有字段名称，成员指针编译进回调，不保存业务对象；需外部同步。
- commit 一次性登记类型及绑定，重复字段、身份冲突、冻结返回错误，不留下该类型。
- 注册写入、metadata 和 builder 的分配/扩展回调异常向调用方传播，不再转换为 out_of_memory/internal；
  显式注册应由宿主执行边界覆盖。纯身份设置、句柄构造等不分配操作仍保留 noexcept。
  builder 只允许提交一次；多个类型的注册不组成整体事务。
- 直接成员适用于无需额外约束的属性；带约束的 setter 必须先校验再修改。
  任意原生属性通过值位置访问；只有 `read_value()` 和基于 `value` 的赋值依赖其表达范围。

底层 `register_type(registry, definition, bindings)` 的非空 bindings 必须与 properties 等长、顺序对应。
空 bindings 仅登记描述，不允许后续追加绑定；需要访问实例时随类型一起提交完整绑定。

## 查询与属性值

`registered_types` 枚举冻结类型；`resolve` 和对象能力的 `find_property` 返回句柄。
`resolve` 支持稳定 GUID 和运行期 `type_id` 两种入口，指向同一份记录。
`register_type<T>` 从 `type_identity<std::remove_cvref_t<T>>` 补齐名称、GUID 和运行期 ID；
显式名称或 GUID 与非空 traits 身份冲突时返回 `invalid_argument`。`resolve<T>` 解析规范化 C++ 类型并直接返回类型句柄。未注册类型仍提供原生能力；
通过 `registered()` 判断是否关联已发布注册数据，基础值无需重复登记。
模板去除顶层 cv/ref；注册 `void` 或传入不匹配的非空 `type_id` 返回 `invalid_argument`。
不对应 C++ 类型的描述保留空 `type_id`，仍可按 GUID 查询。运行期 ID 不进入文件或 IPC。
`property_definition` 的编号和内存访问约束分别使用 `property_id` 与 `property_access`。
注册描述位于 type_definition.hpp，统一访问表 property_ops 位于 ops/property_ops.hpp，提交入口位于 registration.hpp；
property.hpp 保留只读属性句柄、身份、权限和遍历范围。
resolve(id/guid)/find_property 返回可判空句柄，resolve<T> 提供未注册原生类型能力；枚举数量和按索引查询
仍返回 result，未冻结为 not_ready，越界为 not_found。属性范围不复制字段数组，
范围和句柄保活注册表；借用名称不能超过持有者寿命。

原生属性值支持布尔、int64、uint64、float、double、UTF-8 字符串、稳定 GUID、三维向量和四元数。
浮点与数学值必须有限，字符串必须为无内嵌空字符的合法 UTF-8，GUID 值允许 nil；类型或对象身份是否允许 nil，由对应注册/业务规则校验。
字段专属范围和四元数归一化由 setter 校验，失败不得留下部分修改。

属性访问表统一借用原生类型存储，value 转换由 type_ops 的值能力负责。
`instance::read_value()` 和 `instance::assign(value)` 直接操作借用对象。
`value_ref::read_value()` 和 `value_ref::set(value)` 负责属性转换及 setter 调用。
`value` 具有固定的数据类型范围。

property_ops 保存静态 type_ops 指针、可写借用许可和四个可选回调：const_borrow、borrow、
read_construct、write。回调的首个参数是宿主地址。注册表复制访问表，类型表与模块代码须覆盖使用期。
直接成员提供借用；getter 返回稳定左值时提供只读借用，返回值时在临时存储构造结果。
read_construct 成功必须构造正确类型，失败或抛异常不得留下活对象；这是类型擦除适配器契约，
不能通过运行期检查任意 void* 自动验证。write 不得保存输入引用。

未绑定字段或缺少对应方向能力返回 unsupported。数值非有限或文本非法返回 invalid_argument；
getter 显式失败保留原始错误码。访问器异常（包括 bad_alloc）沿执行边界传播，不转换为普通属性错误。
计算属性的临时存储、候选复制与 setter 提交由 Meta 私有实现管理，调用方不接收回调。
按值 getter 无稳定地址。可用 `get()` 持有值后再借用和绑定视图，或通过
`read_path/write_path` 读写路径叶值。序列化自动处理对象和容器。

基础 getter 接收 `const void* object`，setter 接收 `void* object`。对象仅在调用期间借用，Registry
不复制、不持有对象，也不解释 World/Entity 标识。调用方必须保证对象实际类型、寿命及线程访问合法。
空对象返回 `invalid_argument`；不支持运行期校验任意 void* 的实际类型。
setter 应先校验再修改，Core 不回滚第三方回调已经产生的副作用。Prefab 临时数据使用同一 setter，
跨字段联合校验由提交数据的调用方负责。

### 原生拥有值

`value_ref::get()` 将按值 getter 结果直接构造到拥有存储中。
`meta::any::materialize(const_instance)` 对已有对象调用原生复制构造，缺少相应原生操作时
返回 `unsupported`。
`meta::any::borrow(instance)` 或 `borrow(const_instance)` 可显式借用可寻址对象，并保留访问权限。
`clone()` 采用原生复制语义，返回拥有值。

`any::access()` 从存储模式推导权限，空值及只读借用返回 `read_only`，拥有值及可写借用返回 `read_write`。
`any::make<T>(registry, args...)` 原地构造，`generate<T>(registry, factory)` 接受精确返回 T 的工厂。
拥有值在尺寸不超过 32 字节、对齐不超过 `max_align_t` 且可无异常迁移时内联；其余使用匹配对齐的堆存储。
`storage_kind()` 对两种存储统一返回 `owned`。左值 `try_cast<T>()` 校验精确原生身份并传播权限。
`any` 只支持移动。通过 `try_borrow()` 或 `try_borrow_const()` 可取得反射实例。
空值或可写权限不足时返回空实例。借用的宿主由调用方保活；
持有者移动、重置或销毁后，应重新取得借用。修改拥有的 getter 结果后，
调用原属性位置的 `set()` 显式写回。容器子项也可通过 `write_path()` 修改。

### 属性位置

包含 `meta/value_ref.hpp` 后，可以通过 `property.bind(instance)` 取得保留访问权限的属性位置。
位置保活属性元数据，宿主对象由调用方保活。`get()` 对稳定地址返回只读借用，对按值 getter
返回拥有值。`set(const_instance)` 替换整个原生属性，`set(value)` 沿用数据值转换与校验。
只读位置没有 `set()`。可写位置上的 `try_borrow()` 只在可以直接修改实际对象时成功，
带 setter 的引用 getter 可以通过 `try_borrow_const()` 读取。

可写宿主上的只读字段也可取得位置，`writable()` 返回 false。独立副本用 `copy()` 取得；
`modify_copy(f)` 仅在 f 成功时提交，`modify(f)` 可直接修改稳定元素。跨非空 registry 的
整值赋值返回 `invalid_argument`。属性句柄的 get、copy、set 与借用操作复用绑定后的位置。
注册时 `property_borrow::copy` 强制独立读取，`const_borrow` 要求稳定只读地址；
`mutable_borrow` 要求可写稳定左值，显式取得借用可以绕过 setter，整体 set 仍经 setter。
`writeonly<Value, Setter>` 可单独登记只写位置。

序列的 `element(index)` 返回逻辑位置，每次使用重新检查当前范围。普通 vector 的借用随容器重分配失效，
位置可重新取得当前下标对应的对象。`vector<bool>` 的 get 返回拥有的 bool，set 写回该位，at 及直接借用均不提供位地址。
越界返回 `not_found`，结构编辑后的下标定位不保证原元素身份。

路径读写同样以值位置为访问单位。读取保活按值 getter 的结果直至子路径读取完成。
写入沿用候选值与 setter 的逐层提交规则。`property.bind()` 和 `object_view.member()`
都返回逻辑位置。需要直接操作实际对象时，在位置上借用或持有读取值。

## 内建组件与生命周期

`serialization::register_builtin_types` 注册基础值以及 `math::transform`、`math::camera_settings`，
支持默认表和显式独立表，不冻结注册表；重复注册返回 `invalid_argument`。
数学注册实现集中在 `core/serialization/math_registration.cpp`，不依赖 World 或资源模块。
`camera_description` 等业务描述由资源内置注册负责，应用初始化依次注册基础类型及其序列化策略、资源类型。
稳定身份使用 `math::transform::type_guid`、`camera_description::type_guid`。

`function/scene/component_registration.hpp` 提供 `read_component_property`、`write_component_property`：显式接收 `world&`、
Entity、类型 GUID 和字段 ID。先通过 World 接口校验线程与实体并定位节点；普通组件通过同一
适配器捕获、验证和安装，基础反射只操作副本。Transform 保留节点变换入口，确保层级传播。
Editor、Runtime 和运行时 Prefab 覆盖使用这些组件入口；Core 不依赖 World。

Transform 的反射对象为 `math::transform`；Camera 直接使用 `camera_description`，包含
`math::camera_settings settings` 和标记为编辑只读的 `bool is_primary`，不再注册独立属性包装类型。
相机参数通过 `settings` 的嵌套属性访问；活动状态由 World 捕获，序列化仍保存它。
组件运行时属性编辑入口拒绝写入标记为 `property_edit_policy{.read_only = true}` 的字段；活动相机切换使用 World 专用接口。
Transform 字段为平移、旋转、缩放；Camera 的 `settings` 内含 `fov`、`near`、`far`。

Registry 使用原生共享引用管理，不经全局句柄表。独立表在最后一个引用释放时销毁；
默认表由引擎模块持有至进程退出，不随应用关闭清空。
场景服务和场景实例持有引用，Prefab 操作在调用期间借用。
元数据与回调上下文的使用必须在相应所有者销毁前结束；Registry 不拥有回调上下文。

初始化阶段由调用方串行注册和绑定；冻结后的查询与访问器查找可以并发调用。
目标对象的线程规则由访问器决定，内建 World 操作仅允许所属线程调用。

## 类型编解码

`serialization/policy.hpp` 提供独立的 content_codec、reference_policy、object_policy 和 validation_policy，
`serialization/diagnostic.hpp` 提供拥有错误位置文本的 `serialization::diagnostic`。能力与类型、字段一起登记到同一 Registry，不依赖资源层。
`registration::type<T>().extend(serialization::codec<Encode, Decode>)` 推导类型适配；任一函数可为 nullptr，
但至少具备一个方向。同一 builder 不允许重复设置。
每个类型当前只登记一组编解码函数，自定义文件格式标识及版本由 codec 自行校验。

资源引用的默认快照通过目标类型的 `serialization::cap::reference_snapshot` 能力捕获。
该能力在已绑定的资源对象上读取外部引用描述。恢复快照仍经读取上下文的解析器校验并绑定强引用。
显式字段引用策略覆盖类型级策略，自定义 `reference_policy::capture` 继续支持独立的捕获行为。

`serialization::find_policies` 按运行期 type_id 查询冻结 Registry 中的扩展函数表，不登记重复的格式名称。
`serialization::json::encode_bytes<T>` 返回 `result<vector<byte>, serialization::diagnostic>`，`deserialize<T>` 返回
`result<T, serialization::diagnostic>`。成功结果拥有值，失败结果仅携带错误码、路径、字节偏移和消息。
`serialization::diagnostic.error` 保存预期失败的错误码；C++ 分配、访问器和 codec 异常直接传播。
JSON 适配层在 yyjson 返回分配失败后抛出 bad_alloc，不从 C 分配回调抛异常。
语法错误和无法编码的 JSON 值仍返回 invalid_argument；通用 reader/writer 自身返回的错误遵循其接口契约。
其他模块的分配失败分类仍在 PLAN-109 中迁移。
Builder 接收返回上述结果的 C++ codec；擦除后的解码回调返回 `result<ref<void>, serialization::diagnostic>`，
模板接口按已登记的运行期类型 ID 找到回调后移出具体对象，不要求默认构造或移动赋值。
未冻结返回 not_ready，未知类型返回 not_found，空 Registry 返回 invalid_handle。
缺少自定义方向时使用字段遍历；解码若既无自定义函数也无构造能力，返回 unsupported。
回调在 Registry 锁外执行，要求可并发处理不同对象；对象与输入只在调用期间借用。
输入大小限制由文件读取入口控制，反射不负责 I/O、缓存、任务或 GPU 上传。

资源层 `register_builtin_resource_types()` 统一登记材质、采样参数与枚举、ActionMap、Scene、Prefab
的类型及 codec，统一使用默认表。注册集中在 `resource/builtin_resource_registration.cpp`；
codec 文件只提供编解码入口。首次失败立即返回，不回滚已注册内容；重复注册失败。
组件描述随资源入口一起登记。冻结前依次登记 Meta 内置类型、World 基础值和资源类型；默认 initialize_meta 已按依赖顺序集中调用，
无需资源消费者重复注册。Serialization 的 register_builtin_types 提供默认表和显式表版本，独立注册表可据此读写 gneiss::value，无需加载资源模块。
材质直接注册 parameters、texture_uris 及嵌套字段，格式包装器只处理格式头；实际格式见[材质格式](render-asset-formats.md#material)。

## 反射 JSON 与对象校验

注册字段即参与共享遍历，不再需要启用开关。可默认构造的 C++ 类型自动登记构造能力。
已登记的自定义 encode/decode 按方向优先；缺少该方向函数时回退到字段遍历。

```cpp
// math::camera_settings 已独立注册 fov / near / far 和参数校验。
meta::registration::type<camera_description>()
    .property<&camera_description::settings>(
        gneiss::property_id{1}, "settings")
    (serialization::field_policy{.required = true})
    .property<&camera_description::is_primary>(
        gneiss::property_id{4}, "is_primary")
    (serialization::field_policy{.required = true})
    .commit();
```

属性名直接作为 JSON 字段名，支持 bool、int64、uint64、float、double、string、guid、
vector2、vector3、vector4、quaternion；数学值按分量数组保存，GUID 使用规范小写带连字符文本。
属性的稳定身份由 `type_identity` 提供。支持独立注册的嵌套值对象及[容器视图](reflection-containers.md)列出的容器；不支持指针图。
沿用已有属性访问边界：整数严格校验范围，浮点必须有限，字符串为无 NUL 的合法 UTF-8，
GUID 值不能为 nil。四元数的归一化等业务约束由类型校验器决定。

缺失普通字段保留 T 的默认值；`serialization::field_policy::required` 字段缺失返回 invalid_argument。
null 不等于缺失。只读属性不输出，也不从输入写入；read_only 与 required 不能组合，序列化入口返回带字段路径的 invalid_argument；Meta 注册不解释该格式策略。
未知字段忽略，重复 JSON 键拒绝；普通类型不会自动保留未知字段。
字段错误路径使用 JSON Pointer 转义，语法错误提供字节偏移。
沿用属性访问语义：getter 成功但数值/文本内容非法返回 invalid_argument；显式失败保留原始错误码和字段路径。

`.extend(serialization::validation<Fn>)` 接受返回 error 或 serialization::diagnostic 的只读校验函数。
成功诊断的 error 为 success。编码前、解码填充结束后各校验一次，适用于自定义 codec 与反射 JSON。
解码在独立临时对象中写属性，失败析构临时对象；访问器不得产生需要回滚的外部副作用。
校验器和 codec 异常直接传播；临时对象和序列化操作上下文通过 RAII 清理，不承诺回滚回调的外部副作用。

类型擦除入口 `serialize_object(registry, type_id, object)` /
`deserialize_object(registry, type_id, bytes)` 与模板入口共用分派；对象指针必须匹配类型。
不要直接调用查询到的 codec 函数指针来绕过校验或反射回退。
Meta 核心的显式重载使用传入的冻结 Registry；无参重载使用默认表。
业务资源、组件描述及 CPU 解码适配器统一使用默认表，不再保存或接收注册表引用。

Camera / Mesh 组件与 Scene / Prefab 的描述字段通过反射注册。Scene / Prefab 的文件包装
由 asset_file 处理，层级及其他业务合法性由资源校验逻辑处理，结构内容复用通用反射编解码。

## 注册表创建与状态查询

隔离测试可用 Meta 核心 `create_registry()` 创建空表，自行注册测试类型。
需要区分尚未发布和已发布的空表时，先确认句柄有效，再调用 `is_frozen(registry)`。空句柄传给 `is_frozen` 会触发契约断言。
默认表首次创建、查询锁和自定义类型能力查询产生的 C++ 异常向外传播，不伪装为查询未命中。
`resolve`、`property.type()`、`element_type()`、`dynamic_type()` 与实例创建不承诺 noexcept；
直接读取既有句柄的名称、身份、属性范围等操作仍保持不抛异常。

## 元数据与属性值查询

`resolve<T>`、`resolve` 直接返回 `type`；运行期查询未命中或注册表未发布时返回空句柄。
对象能力上的 `find_property` 返回可判空的 `property`；
无冻结记录、未知类型或未知属性返回空句柄。属性读取和写入另行报告操作失败。
`serialization::find_policies` 返回 `result<serialization::type_policies>`。
句柄保活冻结 Registry；名称借用该表，不保活业务对象。
`instance::read_value()` 返回 `result<value>`；成功快照拥有字符串等数据，可在 Registry 释放后使用。
getter 显式失败或数值/文本内容非法时返回错误；成功却返回错误类别属于适配器契约违例，触发断言。
抛出的异常直接传播，不交付部分属性快照。
写属性仍返回 error；编解码与序列化模板返回 result。

## 无 GUID 对象边界

`registration::type<T>().name("名称")` 可以注册没有持久 GUID 的 C++ 对象；名称已有 traits 时可省略。
`resolve<T>`、view、member、getter/setter、嵌套对象按运行期 type_id 访问，
不能通过 nil GUID 查找这些类型。普通静态类型 JSON 内容不携带身份，可正常编解码。
多态 `$type_guid/$content` 必须有非空 GUID，否则编码返回 unsupported。
对象 value 快照使用稳定 GUID 标识结构，capture/apply 对无 GUID 对象返回 unsupported；
不把进程 type_id 写入文件，也不把所有 nil GUID 对象视为同一种快照。

## 默认注册表与启动

`meta::default_registry()` 返回进程共享的 `registry_ref`，只创建表，不登记内置类型、不冻结。
定义位于 engine 编译单元；各模块应链接同一引擎，不能把引擎静态复制到多个动态库后期待共享状态。
未冻结时按 ID 或 GUID 调用 `resolve` 返回空句柄，`registered_types` 返回空范围，需要冻结表的序列化入口返回 `not_ready`；
静态 `resolve<T>` 与 `view(T&)` 仍可使用原生类型能力。
`meta::registration::type<T>()`、`register_type<T>(definition)`、
`resolve<T>()`、属性访问和 `serialization::json::encode(object)` / `serialization::json::decode<T>(bytes)` 使用默认表；
显式 registry 重载保持原行为。

业务模块需要已登记字段或策略时，可将宿主发布的表传给查询、序列化及视图入口。
迁移期间旧的无参入口仍在 Meta 或 Serialization 内部取得默认表。
`const_instance::from_object(type, address)` 和可写版本接收已解析的 `meta::type`，错误按 result 返回。
`serialization::json::encode_instance(view)`、`serialization::json::read_into(view, bytes)` 使用
视图自身绑定的注册表，不重新获取默认表，因此独立表的字段与 codec 语义保持不变。
Meta 内部递归与 codec 回调仍保留显式上下文；注册表机制测试允许直接验证默认表。

独立宿主用 `create_engine_registry(register_project)` 取得含序列化内置类型、资源及场景组件的冻结表。
可选回调签名为 `error(meta::registry_builder&)`，在内置类型登记后同步执行。每次调用构建一张新表，
失败时只丢弃本次构建。资产导入与 cook 将该句柄传入文件写出与纹理设置读取；每个读写上下文只在本次操作内复用。

`app::application::create(config, registry)` 接收冻结表，空句柄或尚未发布返回 `invalid_argument`。
应用保活表至关闭，首次 step/run 装配的资产管理器及在途加载任务使用这张表。调用者可在 create 成功后释放自己的句柄。

旧宿主入口 `gneiss::initialize_meta(callback)` 返回 `result<meta::registry_ref>`。它先登记内置类型和资源，
再同步执行无参项目回调并冻结默认表。Runtime 和 Editor 启动时各自通过
`create_engine_registry(protocol::register_types)` 发布本地表，并将句柄交给 Application 和 IPC 会话。
初始化期间不得并行修改或手动冻结默认表，callback 不得重入初始化函数。

首次注册返回预期错误会保留失败结果，表不冻结；后续无参调用返回原错误。
初始化回调的意外异常向宿主执行边界传播，由自有宿主致命处理，不作为可恢复初始化失败继续运行。
已启动后再提供 callback 返回 `invalid_state`。不支持运行期扩充、重置默认表或插件热卸载。
独立 registry 仍可通过 `create_registry()` 创建并按原接口注册、冻结，不受默认表状态影响。

`type::id()` 提供已注册 C++ 类型的进程内身份，供 GUID 分派后进行类型检查；不会持久化。
默认启动也注册 Camera、MeshRenderer 的描述类型与 codec，文件协议见[场景格式](scene-format.md)。

## 嵌套值对象

成员绑定 `.property<&T::member>()` 可指向独立注册的 C++ 值对象。
`property::type().id()` 为成员的运行期类型 ID，`type.guid()` 为其稳定身份，
`type.kind()` 为 object；它不占用通用 value 的新类别。冻结时检查子类型已登记且两种身份匹配，
缺失子类型返回 not_found，身份不匹配返回 invalid_argument。登记顺序不限。

对象视图的 `member()` 返回借用字段实例；地址仅在父对象存活且地址稳定时有效。
可写访问用于解码中的临时对象，禁止与父对象的其他写操作并发。
普通 `read_value/assign` 不对嵌套对象作字节复制，返回 unsupported。
自动成员绑定要求值对象可移动赋值；不提供嵌套 getter/setter；直接成员可标记 read_only。

反射 JSON 对同一文档递归读写，根深度为零，最多允许 64 层嵌套成员；超限返回 invalid_argument。
子类型自定义 codec 按方向优先，但必须使用 JSON 对象内容；二进制 codec 不适合作为嵌套 JSON 属性。
自定义解码返回独立子对象，验证后移入父成员；反射解码直接填充临时父对象中的成员。

缺失非必填对象时保留父对象的成员默认值，并执行子类型校验；提供对象时，子类型的必填字段规则生效。
子类型校验失败的路径包含完整父路径，如 `/settings/near`；子 codec 的片段字节偏移不冒充整份文档偏移。
任一步失败均释放临时父对象，调用方不会接收到半成品。访问器和校验器不得依赖外部回滚。

相机描述的 C++ 数据为 `camera_description { math::camera_settings settings; bool is_primary; }`。
`camera_settings` 的身份通过外部 traits 定义，数学属性由 Serialization 内置组合注册；透视参数校验由资源组件领域入口和 World 采用时执行，数学类型本身不依赖 Meta。
Camera 直接绑定 settings 和 is_primary，文件内容为：

```json
{"settings":{"fov":1.0,"near":0.1,"far":100.0},"is_primary":false}
```

未发布的原扁平相机描述不再读取；仓库资产与生成脚本同步更新。
World 运行期属性与 IPC 仍保留既有名称，这些协议不等于资产文件中的嵌套结构。

## 属性句柄与范围

`cap::object::properties()` 与对象视图的 `properties()` 直接返回 `property_range`。
未注册、无效或非对象类型返回空范围；空范围不等于已注册空对象，通过 `registered()` 区分。
序列化、快照和编辑等操作在需要注册数据时显式检查，仍返回操作错误。
范围和迭代器保活冻结注册表，直接访问冻结属性数组，不为每次遍历复制属性列表。
范围只读；下标访问要求 index 小于 size，end 不能解引用。

```cpp
auto fields = root->type().capability<meta::cap::object>().properties();
for (auto property : fields) {
  auto member = property.bind(*root);
  if (!member) return member.error();
  // property.name()/type()/capabilities() 查询同一份冻结定义。
}
```

`property::bind` 校验注册表及字段声明类型；即使属性 ID 相同，也不能用于不相关类型。
派生对象上的继承属性继续通过实例访问完成基类地址调整。
句柄不持有目标对象；只读访问、getter 临时值与可写访问规则同下述实例视图。
实例现命名为只读 const_instance、可写 instance；旧 mutable_instance 名称与静态 from 模板工厂已移除。
元数据查询统一返回 type/property 句柄，不再提供复制信息结构的查询接口。

## 实例视图

`meta/instance.hpp` 提供 `basic_instance<Access>`；只读 `const_instance` 与可写 `instance`
分别是 false/true 特化。两者保存类型句柄和实际对象地址。
`access_mode::read_write` 允许请求写操作，具体支持情况取决于操作表。实例和值位置通过 `as_const()` 借出同一对象或位置的只读句柄。自定义 Contract 用 `template<meta::access_mode Access> using view_type = ...` 传播权限；能力 View 降级时复用已选绑定。
根视图通过 `meta::view(registry, object)` 创建，也可省略 registry 使用默认表；
可写对象直接返回 `instance`，const 对象直接返回 `const_instance`；需要主动只读时传 `std::as_const(object)`。仅接受实际对象的左值，
不接受临时对象。模板 view 可访问未注册类型的原生能力；属性访问需要已发布的注册数据。
静态借用不返回错误包装；类型能力查询或分配异常仍向外传播，不承诺 noexcept。
类型 ID 先经 `resolve(registry, id)` 解析；`from_object` 不再负责注册表查询。
`from_object(type, address)` 使用调用方已解析的对象类型，也支持无 C++ ID 的动态字段描述；
它检查类型类别及非空地址，不额外要求注册。两种入口都要求地址与类型匹配、目标仍存活。

```cpp
auto root = meta::view(registry, std::as_const(camera));
auto object = root.capability<meta::cap::object>();
if (!object) return object.error();
auto settings = object->member("settings");
if (!settings) return settings.error();
auto stored = settings->get();
if (!stored) return stored.error();
auto settings_object = stored->try_borrow_const().capability<meta::cap::object>();
if (!settings_object) return settings_object.error();
auto near = settings_object->member("near");
if (!near) return near.error();
auto snapshot = near->read_value(); // result<value>，拥有读取结果
```

对象视图的 `member(name)` 和 `member(property_id)` 返回同一种值位置。对象能力支持 `properties()` 枚举。

`read_value()` 要求有效且仍存活的借用实例，默认空实例读取触发断言。
已绑定对象访问器必须返回成员存储地址；空强引用仍是合法值，不等于空成员地址。
读取继续返回 `result<value>`，保留 getter 失败、内容校验和不支持该能力的诊断。
基础属性支持 `read_value()`；`kind()` 区分 invalid、empty、scalar、object、sequence、associative、optional、reference、variant；
`scalar_kind()` 区分基础值类别。`guid()` 返回静态稳定身份，容器通常为空；
`type_id()` 为对象、容器和容器元素提供运行期身份，普通标量属性仍通过 value_kind/GUID 标识。

基础属性视图保存父对象和属性位置，读取时调用原 getter，返回自有 value。
即使 getter 返回临时字符串，也不会借用该临时值；已经读取的快照不随父对象变化。
再次 read_value 则读取父对象当前值。基础属性的 object_data 返回 unsupported。
对象视图的 object_data 返回借用的对象地址，不复制嵌套对象。

`meta::view(T&)` 返回可写视图；`as_const()` 转为只读视图，不提供反向转换。
assign 的目标实例、实例复制的来源实例以及 replace 的目标必须有效且借用存活；
这些写操作使用默认空实例时触发契约断言。类型不匹配、非法标量内容、能力缺失和 setter 拒绝仍返回错误。
replace 在独立候选中初始化，初始化失败直接返回其错误且不调用 setter；成功才提交给 setter。
属性候选构造器必须返回非空对象，分配异常向执行边界传播，不以空指针伪装 out_of_memory。

可写 member 拒绝只读/无 setter 的属性，通过 assign 执行原 setter 的校验与错误语义。
只读属性仍可通过 as_const().member 读取。单字段编辑不自动执行整对象跨字段校验，业务方应在
完成编辑后执行对应验证。嵌套自定义 codec 的整体赋值通过 move_from(instance) 接入，先校验来源类型，
成功后移动源内容；该接口不提供失败回滚，不应用于承诺原子编辑的业务对象。

视图持有 Registry 以维持元数据寿命，但不持有根对象。父对象销毁、移动或内部地址失效后，
相关视图不可再使用。子视图不依赖根视图变量自身的寿命。共享视图不意味着目标对象线程安全，
修改与读取仍需调用方同步。from_object 是内部类型擦除入口，调用方必须保证实际对象匹配传入的类型。

现有反射 JSON 的属性枚举、基础值读写、嵌套遍历和子 codec 赋值均通过实例视图完成。
字段实例在定位时绑定冻结访问器与宿主地址，由实例中的注册表引用保活访问器；
后续 read_value/assign/replace 直接执行绑定，不重复按字段 ID 查询注册表。
动态注册描述可用 `instance::from_object(type, address)` 借用，即使没有 C++ 类型 ID；
调用方仍须保证地址与类型匹配。普通 C++ 对象使用 `meta::view(object)`。
注册表只负责注册和查询，不再提供独立的属性读写执行入口。

容器注册、访问与 JSON 规则见[反射容器视图](reflection-containers.md)。


## 原生描述与文件包装

材质的 parameters、texture_uris 以及 Scene/Prefab 的普通对象字段直接注册原生成员。
Scene/Prefab 不缓存来源版本或派生依赖列表，依赖由组件描述按需收集。
组件动态分派使用通用引用反射，Prefab 组件覆盖按成员反射，属性覆盖按 key/value 成员反射；保存直接从描述生成文件，
不合并旧 JSON 或保留未知扩展字段。Scene 的 parent 键映射原生 object_address，object/source 均通过 GUID 的通用规则编解码；具体见场景格式参考。

`.metadata(serialization::object_policy{.reject_unknown_fields = true})` 启用严格字段检查；默认 false 保留忽略未知字段行为，两者都拒绝重复键。
特殊类型通过通用 reader/writer 操作注册，签名和上下文规则见[序列化接口](serialization.md)。
普通类型不注册格式专用 codec；资源文件包装在 asset_file 入口执行。
内部 JSON 适配头为 serialization/detail/json_adapter.hpp，IPC 使用 read/write 或 read_value/write_value。
value 的标签与引用内容由通用 variant 和引用遍历处理，JSON 仅适配基础节点。
材质文件包装仅处理 format/version，直接读写 v6 原生描述，不再创建文件数据副本类型。
材质、Scene/Prefab 及其嵌套组件使用已初始化并冻结的默认表；业务注册入口不接受独立表。

原生窄整数和枚举通过现有 int64/uint64 标量访问，写入先检查原生底层范围；
枚举定义域由所属类型 validate 校验。它们的属性 GUID 表示规范化后的整数存储类型。
vector4 使用独立 vec4 标量身份和四分量 JSON 数组；旧 IPC 的四元数类型不承载 vector4。

### 资源文件外层包装

Material、Texture、Action Map、Scene 与 Prefab 使用 resource/asset_file.hpp 共用文件包装：
验证唯一的 format/version、对象根与配置的字节上限，内容交给反射字段序列化。
编码拒绝反射字段占用 format/version 名称，并在添加格式头后检查完整输出大小。
Material 保持版本 6，非零未知版本返回 unsupported；Action Map 保持版本 1 与 1 MiB 上限，
版本为非零未知整数时返回 unsupported，缺失或非法版本返回 invalid_argument。业务字段校验仍由各类型的 validate 完成。

vector2 使用独立 vec2 身份及 `[x,y]` 数组，严格检查两个有限 float 分量。
value_kind 使用显式分组编号，与 variant 下标无关。Prefab 与 IPC 使用通用 $kind/$content，
vec2、vec4 和 quaternion 保持独立分支，矩阵按列优先数组保存。

## 类型视图

`meta::const_instance::type()`（包括可写实例）返回其持有的轻量 `meta::type`，不重新查询注册表。
实例的类型身份、类别和原生能力统一由此句柄提供，不重复缓存；冻结后需要新注册数据时重新创建视图。
视图持有原注册表，
不拥有业务对象；`kind()` 查询结构类别，`scalar_kind()` 查询 value 的承载类别，
`is_enum()` 区分 C++ 枚举与整数，`id()` 保留枚举自己的运行期类型身份。
枚举 GUID 来自自身注册数据；未登记 GUID 时为空，不冒用整数 GUID。

`type.capability<cap::enumeration>().entries()` 直接返回只读 span，借用冻结注册表中的枚举项；没有注册记录、非枚举或
无效类型返回空范围。通过 `is_enum()`、`registered()` 和类型句柄的 bool 判断区分这些状态。
借用结果不得超过能力句柄或注册表的生命周期。`properties()` 返回保活注册表的属性范围。
元素类型通过对应容器 capability 查询；调用 element_type() 要求能力有效。
模板注册会将静态原生能力关联到注册记录，按 ID/GUID 查询或 registered_types 枚举时保留这些能力。
纯运行期定义可不关联原生能力，不会因此获得容器或引用操作。
类型句柄的相等比较包含注册表身份：有运行期 ID 时比较 ID，否则比较 GUID；
两个空句柄相等。跨表判断同一种 C++ 类型或持久类型时，显式比较 id() 或 guid()。

属性面板的 `draw_property_value` 接收类型视图和 value，检查存储类别匹配后从类型查询
枚举选项。枚举容器元素也走此路径；注册表无需为每个属性复制枚举列表。
property 句柄通过 type() 返回属性值类型，不重复保存
kind/category/object_type/enum_type/choices/type_guid。属性提供 id、name 和 capabilities 查询。
属性类型持有原注册表，不新增注册表或循环所有权。

### 不依赖实例的类型查询

包含 `resolve.hpp` 后统一使用 `meta::resolve`，返回可判空的 `meta::type`：

```cpp
auto native = meta::resolve<T>();
auto scoped = meta::resolve<T>(registry);
auto by_id = meta::resolve(registry, runtime_type_of<T>());
auto by_guid = meta::resolve(registry, type_guid);
// 标识查询也有使用默认注册表的版本。
auto default_id = meta::resolve(runtime_type_of<T>());
auto default_guid = meta::resolve(type_guid);
```

模板入口去除顶层 cv/ref，直接取得原生能力；未注册或注册表未冻结时仍可使用原生能力，
但没有已发布的注册字段、枚举项或元数据。按 ID/GUID 查询要求冻结注册表；空表、未冻结、
零标识或未找到均返回空句柄，不返回 result/error。两种入口均不隐式注册类型或修改注册表。
内建标量复用 value 的静态类型集合，无需重复登记。`registered()` 用于区分原生能力与注册信息。
按 ID 查询可发现已注册属性引用的容器
及其嵌套元素；查询不会把任意容器隐式加入全局表。容器没有独立稳定 GUID，枚举仍使用
运行期身份；GUID 查询不把枚举当成其底层整数。窄整数的 ID 保留 C++ 类型身份，其 GUID
沿用现有整数存储类别，因此 GUID 查询返回规范的 64 位承载类型。

面板和 JSON 序列化通过类型视图判断结构和标量类别；具体读写仍由 const_instance 完成。
包含自定义 getter/setter 的属性不会因新增类型操作表而绕过访问器。

## 对象所有权

`engine/core/ref.hpp` 提供 `ref<T>` 与 `make_ref<T>`，不要求类型继承共同基类。
资源层 `asset_ref<T>` 是它的语义别名。反射解码对象、组件描述的不可变内容以及编辑器
整对象编辑载荷共用该拥有者；复制保留同一控制块，转换为 const/void 不改变删除器。

`make_ref` 创建普通 CPU 对象；需要线程限定销毁的资源继续使用资源工厂的自定义删除器。
`get()` 和 `meta::const_instance` 是借用入口，调用方须保留拥有者，不能由借用指针重新创建所有权。
共享引用不保证对象数据线程安全，引用环须由弱引用或对象 ID 打破。

引用属性的持久化支持范围见下节；不代表任意共享对象图均可自动编解码。
资源标识、场景 GUID 和内嵌组件描述仍按各自已有格式处理。设计边界见
[ADR-098](../decisions/ADR-098-object-reference-ownership.md)。

### 引用属性访问

注册 `ref<T>` 成员后，`property.type.kind()` 为 `type_kind::reference`，
`cap::reference::element_type()` 返回静态目标类型；目标对象类型仍需注册。ref<void> 不支持字段反射。

通过 `const_instance::as_reference()` 获取 `const_reference_view`，再用 `get()` 获取只读借用目标。
`instance::as_reference()` 返回可写引用视图，get 仅对 ref<T> 的可写目标有效；
ref<const T> 返回 unsupported，可通过引用视图的 as_const().get() 读取。
has_value 检查是否非空；视图本身不持有目标强引用。
const_reference_view::get 对空引用返回 not_found。引用不是标量；可变 meta::object 目标支持 value 强引用传递，其他引用的 read_value 返回 unsupported。

`reference_view::assign(source)` 接受只读引用视图，对完全相同的 ref 类型共享控制块，不复制目标；
不同目标类型（包括 const 差异）返回 invalid_argument，不隐式推断派生转换。
引用视图的 `reset()` 返回 void，释放当前引用，不影响其他强引用；视图不会自动延长目标寿命，
重置/替换后应重新获取目标视图。
`const_reference_view::has_value()` 直接返回 bool；`owner()` 直接返回 `ref<const void>`，
空引用对应空强引用，非空结果显式保活目标；`actual_type()` 查询实际运行类型。
可写视图的 `assign_owner(type, owner)` 接收声明目标类型句柄，调用方须保证擦除指针与类型匹配；比较运行身份，不要求注册表相同。
修改目标会被所有共享拥有者观察到，不提供写时复制。
实例的 registry() 返回所持有的注册表；普通字段继续使用 get/member 后的
read_value()/assign()。受约束属性经 setter 写入，序列化在内部创建整体候选，
调用方不判断是否需要替换，也不管理候选。

默认反射 JSON 按值内联引用：空引用输出 null，普通 ref<T> 输出目标字段。
声明类型通过 registration::type<T>().polymorphic() 显式启用多态后，输出
`{"$type_guid":"实际类型 GUID","$content":{...}}`。具体类型通过 base<Base>() 注册
安全基类转换，未知/无关类型在构造前拒绝；未声明多态的引用不能保存派生对象。
具体类型可使用反射字段或已有自定义 JSON codec，后者仍需输出 JSON 对象。

多态对象继承 meta::object（object.hpp），具体类可用 object_type<Derived, Base>
（object_type.hpp）提供静态类型能力与完整对象地址。对象不保存注册表或类型句柄。
dynamic_type() 返回 meta::type；带 registry_ref 的重载使用指定注册表。
未注册对象仍返回有效的静态类型，registered() 为 false；没有静态描述时返回空句柄。
持久身份使用 dynamic_type().guid()，不再提供独立 dynamic_guid()。
引用视图使用自己的注册表解析动态类型，多继承引用仍通过 dynamic_address() 取得完整对象地址。
const_reference_view.get() 返回实际类型视图；ref<const T> 只允许读取目标。
base 链同时用于身份校验、指针调整和继承属性访问。freeze 合并完整继承链的属性，
按属性 ID 排序；任意祖先与派生类的属性 ID 或名称冲突返回 invalid_argument，不提供遮蔽。
基类尚未注册返回 not_found；冻结失败不会留下部分合并结果，可补齐注册后重试。
property::declaring_type() 返回属性所属注册表中的声明类型 `meta::type`；
原生实例用运行期身份定位父对象及继承字段，对象视图定位字段时
自动按注册的 upcast 链调整基类地址，支持基类在完整 C++ 对象中具有非零偏移。
字段实例保存调整后的声明类型地址，普通调用方无需处理 upcast 或访问器。继承字段同样参与 JSON、value 捕获/恢复，遵守 required、
read_only 与 setter 校验，不需要在每个派生类重复注册。

重复引用独立保存并恢复为不同对象，不保持内存共享身份。递归活动路径检测循环并报错，
最多 64 层嵌套；不生成自动 `$root` / `$objects` / `$ref` 对象表。
需要持久化共享身份的业务显式保存对象列表及 object_id；外部资产继续使用资源 URI。
自定义 codec 自行调用序列化会建立自己的上下文，须自行避免跨 codec 的递归环。
设计边界见 [ADR-103](../decisions/ADR-103-inline-polymorphic-references.md)。

### 跨进程组件描述

Runtime 和 Editor 分别通过 `create_engine_registry(protocol::register_types)` 发布本端的表。
IPC 会话用本端的表解码组件描述，两端都需要登记消息中使用的项目类型。
独立运行的 IPC 集成测试同样需要遵循此启动约定。协议解码本身不隐式初始化或冻结注册表。

### GUID 的 JSON 表达

按反射类型解码：GUID 的 null 恢复为 guid{}，规范 UUID 字符串按 GUID 解析，其余 JSON 类型拒绝。
非 nil GUID 保存为字符串，nil 保存为 null；全零 UUID 字符串仍可解析，重新保存统一为 null。
字段缺失沿用 required/默认值规则，不等同于显式 null；非空身份约束仍由业务校验负责。
此规则不依赖 optional 反射，也不改变 ref 的所有权和空引用规则。

### 枚举名称的 JSON 表达

字段扩展 `serialization::field_policy{.enum_name = true}` 使 JSON 使用枚举注册项的名称。C++ 属性保持枚举类型，
类型视图仍可查询枚举列表，`read_value()` 仍返回底层 int64/uint64。未标记属性保持数字编码。
名称编码拒绝未注册值；解码只接受已注册名称，拒绝数字、null 和未知名称，诊断定位到属性路径。
该标记用于枚举属性，不是任意容器或对象的格式转换选项。

Texture 描述注册 source、color_space、usage 三个必填字段；后两者使用 enum_name。
文件保持 gneiss.texture v2、字符串枚举及 normal 必须配 linear 的校验。调用描述 codec 前
需初始化默认 Meta 注册表；不会自动启动 Application 或 GPU。

### 非标量 getter/setter 属性

`registration::type<T>().property<Getter, Setter>(id, name)` 支持嵌套对象、序列、关联容器和引用。
非标量 getter 可返回 U 或稳定的 const U&；setter 接收完整 const U&，返回 error
或 void，负责先校验再修改，失败须保持旧属性。未知 U 仍需按原规则注册。

此绑定的 instance 支持 assign/move_from 整项替换，但不提供可写对象地址、
可写容器/引用视图或可写子属性；通过 as_const() 读取嵌套内容。属性替换后重新获取借用视图。
反序列化先创建独立默认候选并完成解码，然后调用 setter；解析失败不调用 setter。
setter 返回的业务错误定位到属性，嵌套解码错误保留具体子路径。
这只保证单个受约束属性的替换边界，不承诺整个父对象或任意回调副作用的自动回滚。


## 可选值反射

`std::optional<T>` 对应独立 `type_kind::optional` 和 `optional_ops`，不改变值所有权，
也不引入共享引用。`type.capability<cap::optional>().element_type()` 返回 T 的类型。
通过 `const_instance::as_optional()` 获取只读借用视图，提供直接返回 bool 的 `has_value()` 和保留失败诊断的 `get()`；
可写视图增加 `ensure()` 和 `reset()`。空值的 `get()` 返回 not_found；T 无默认构造时，
空槽位的 ensure 返回 unsupported。清空、替换或移动宿主后须重新获取内部视图。
optional 本身不支持 read_value，须先 get 后读取内部值。

JSON 空 optional 编码为 null，有值直接编码 T；缺失字段保留默认构造值，显式 null 清空。
内部有值却编码为 null 时返回 unsupported，避免与空 optional 混淆，例如含 nil GUID、
空 ref 或空内层 optional。普通嵌套对象和容器沿用现有遍历与校验。
非标量 getter/setter 属性只开放只读 optional 视图，解码走临时候选和整项 setter，
不能借 ensure/reset 绕过 setter 校验。此能力不自动为编辑器增加可选值控件。

Variant 的标签与视图规则见[Variant 分支反射](reflection-containers.md#variant-分支反射)。

## Value 对象引用

对象分支的共享、比较和持久化规则见[通用值](value.md#对象强引用)。

const_instance::read_value 对可变目标的 ref<T>（T 派生自 meta::object）返回共享强引用；
instance::assign 对可直接访问的引用槽接受兼容对象或空引用，错误类型不改变旧引用。
需要 setter 整项替换的属性仍使用 assign，避免绕过业务校验。
这些属性仍为 reference 类别，不变成 scalar。ref<const T> 不转换为可变对象引用；
普通结构体继续使用 const_instance，const 引用仍可通过 const_reference_view 访问。

原生 value 槽位也支持 const_instance::read_value 与 instance::assign；复制对象分支仍共享引用，不意味着生成快照。

## 序列化格式边界

序列化实现位于 `engine/core/serialization/json.cpp`，普通调用包含 `serialization/json.hpp`。
`serialization::json::encode` 返回 JSON 文本，`encode_bytes` 返回相同 JSON 的字节；
`decode<T>` 接受文本或字节。两种入口均提供 context-first 和默认上下文版本。
Meta 不再提供含糊的 serialize/deserialize 入口。

注册表保存构造、继承和不可变扩展元数据；Serialization 从扩展解释编解码与校验策略。
字段遍历默认启用，`.extend(serialization::codec<Encode, Decode>)` 提供特殊类型的通用操作。
资源二进制协议通过 asset_decoder 显式注入解码函数。

字段遍历已独立于 JSON 后端，接口与限制见 [序列化](serialization.md)。

## 类型能力与序列化绑定

`type_definition.object` 保存构造与继承适配操作，消费者通过 `cap::object` 查询能力。
`base_type()` 返回可判空基类；`can_construct()` 表示是否登记构造器，具备对象能力不等于可构造。
`construct()` 返回 `result<ref<void>>`；所有者管理存储，能力句柄提供类型上下文，借用不可超过所有者寿命。
缺少构造器返回 unsupported，构造器抛异常直接传播，成功返回空存储属于契约错误。
`is_a(type)` 查询可转换关系；对象视图 `cast(type)` 调整地址并保持 const 属性，不保活实例。
序列化复用这些入口，不直接读取原始 object_ops 或自行遍历继承链。
各序列化策略分别存在类型扩展元数据中，通过
`serialization::find_policies` 查询；`type_definition` 不定义专用序列化字段。
两者由同一注册表保存；继承关系不自动启用多态保存策略，校验时机保持不变。

### 类型与属性扩展元数据

`registration::type<T>().metadata(value)` 为类型登记扩展；
`property(...)(extension, ...)` 或 `readonly(...)(extension, ...)` 为当前属性登记扩展。
property 返回借用注册器及字段索引的局部代理；后续字段扩容不影响索引，
注册器移动或销毁后代理失效。类型 metadata/extend 与字段 operator() 的作用域分开，
不附加扩展时可直接继续 property 或 commit；代理销毁不隐式提交。
扩展以其 C++ 类型为键保存独立的只读值，同类重复登记返回 invalid_argument，
预期失败在 commit 返回，不登记半个类型；扩展构造或工厂抛出的异常直接传播。
`type::extension<E>()` 和 `property::extension<E>()` 返回借用指针，缺失时为 nullptr。
句柄保活元数据；元数据结构中的借用指针仍由提供者负责寿命。
Meta 不解释扩展内容；其用途及策略优先级由消费模块定义。

## 注册名称的存储与借用

注册表内部的类型名、属性名和枚举项文本由 `string_name` 字符串池共享。
注册 builder 在提交前拥有临时字符串；校验和重复注册检查通过后才将名称入池。
普通失败注册不增加名称条目；内存分配异常不承诺回滚已经入池的文本。

`type::name()`、`property::name()` 仍返回 `std::string_view`。
`enum_entry::name` 为文本视图：手工注册输入须保持至注册调用返回；builder 的 `.value()` 会复制输入。
查询得到的名称借用池内不可变文本至 Engine 卸载，枚举项集合本身仍借用所属注册表。
枚举查询名称为完整的 NUL 结尾文本，空名称的 `data()` 可以为空。

名称排序仍按文本；按名称查询不会将未知文本加入字符串池。
序列化仍输出名称文本，不保存指针或运行期哈希。
条目不单独回收，因此对象名称、URI、用户输入等动态字符串不自动迁移到此池。

### 能力查询与适配器前置条件

实例的 `capability<cap::object>()`、`as_sequence/as_associative/as_optional/as_reference/as_variant()` 和
`property::get()` 是检查式入口：空实例/空属性返回 invalid_state，能力缺失返回 unsupported，
成员缺失返回 not_found；跨注册表或不匹配的属性身份仍返回 invalid_argument。
它们用于从动态类型逐步取得借用，与要求有效借用的 read_value/assign/replace 区分。

内部适配器在索引、存在性及能力检查通过后必须返回有效存储；返回空地址属于契约违例，
由实例构造入口断言。外部类型擦除入口 from_object 仍验证空地址及对象类型；空类型返回 not_found，不再区分解析时的未冻结与未找到。
借用失效不一定能被检测，调用方仍须遵守容器修改、引用替换及对象销毁后的有效期约定。

## 整体值转换与结构类别

`value_ops` 是独立于结构类别的能力，`value_traits<T>` 可为对象提供 `read(const T&) -> value`
和 `write(T&, const value&) -> error`。特化需在首次查询该类型前可见，并声明 `enabled = true`。
自定义写入应在失败时保持目标不变。内置标量自动提供转换。

`instance::read_value()` 与 `assign(value)` 使用这项能力；没有适配的对象仍返回 `unsupported`。
通过 setter 修改的对象属性在独立候选上转换，成功后调用 setter，保留其业务校验。
直接访问使用借用对象，整体读取返回值；视图保活 registry，但不延长目标对象生命周期。

提供整体转换不会把对象改为标量，也不会替代默认 JSON 字段遍历。`aabb3` 尚未增加原生
value 分支；本能力不等于任意 C++ 类型均可存入 value。

文件表示的显式适配见[序列化接口](serialization.md#值类型的文件表示适配)，与 value_traits 独立。

## 静态类型表示

cap::representation_traits<T> 与 value_traits<T> 分别提供原生表示转换和整体 value 转换，
都是独立于注册数据的可选能力。type::capability<cap::representation>() 返回可判空的能力；
其 encode(source, consume) 与 decode(read, consume) 同步访问表示和候选临时值，
借用只在回调中有效。具体约束及用法见[序列化参考](serialization.md#值类型的文件表示适配)。

## 类型能力与实例视图

`meta::type_ops` 位于 `ops/type_ops.hpp`，与各项 ops 同属 meta；静态生成器 `detail::ops_of<T>()`
及内部遍历辅助仍属 detail。普通调用方使用视图，不直接操作函数指针表。

`type::capability<cap::sequence>()` 返回可判空的 `cap::sequence`，提供 `is_fixed_size()`、
`has_identity()` 和 `element_type()`；无需构造容器实例，因此也可用于 Prefab 路径校验。
`instance::as_sequence()` 仍返回实例视图，负责实际容器的元素访问和修改。
capability 保活类型上下文，不保活对象；类型专属查询和表示转换要求有效能力，先检查 bool。
容器 bind 的失败通过 result 返回，具体规则见下文。

表示能力使用示例：

```cpp
auto capability = source.type().capability<meta::cap::representation>();
if (!capability)
  return error::unsupported;
return capability.encode(source, consume_representation);
```

表示编码要求源实例与 capability属于同一类型及注册表，不匹配返回 invalid_argument。
解码不要求目标已存在；候选在 consume 回调返回后销毁，需要保留时显式复制或移动。

### capability 绑定实例

类型级 capability 不绑定对象。cap::sequence、cap::associative、cap::optional、
cap::reference、cap::variant 通过 bind(source) 返回对应的实例 view，保留 source
的编译期可写性。cap::representation 直接 encode/decode，不要求实例 view。

```cpp
auto sequence = source.type().capability<meta::cap::sequence>();
if (!sequence)
  return error::unsupported;
auto elements = sequence.bind(source); // result<对应只读或可写 sequence view>
if (!elements)
  return elements.error();
// 也可以一步查询并绑定：
auto same_elements = source.capability<meta::cap::sequence>();
```

能力缺失时查询返回空 capability。bind 对无效源返回 invalid_state，能力缺失返回
unsupported，类型或注册表不匹配返回 invalid_argument。已有 as_sequence 等
实例便捷入口复用该绑定规则；可读借用不会自动升级为可写访问。

八个内置 Contract 共享类型查询与 Facade 基类。带实例操作的能力通过 View 基类复用已选绑定。
视图继续遵循实例借用及容器结构修改后的失效规则，持有 capability 不保活被绑定的对象。

### 模板能力与注册配置

Meta 定义的序列和表示能力分别使用 `cap::sequence` 和 `cap::representation` 作为 Contract。类型查询返回相应的 Facade；sequence 的 bind 返回保留访问权限的 `cap::basic_sequence_view<Access>`。序列化模块定义 `serialization::cap::reference_snapshot`，资源模块负责其适配。

```cpp
template <gneiss::meta::cap::contract C>
auto query(gneiss::meta::type t) {
  return t.capability<C>();
}

std::vector<int> values{1, 2};
auto source = gneiss::meta::view(gneiss::meta::registry_ref{}, values);
auto sequence = query<gneiss::meta::cap::sequence>(source.type());
auto view = sequence.bind(source);
```

原生序列类别和表示槽各指向一份静态绑定，查询直接取得其 Ops。通用静态能力使用 Contract 身份查询，注册能力从当前类型记录取得配置。结构类别和固定表示的来源在编译期确定。移动能力命名空间后，各模块须用相同头文件重新编译；自定义序列及表示 Traits 需在 `meta::cap` 命名空间特化，并声明 `using value_type = 被适配类型`。

类型所有者通过 `static_capability_traits<T>` 提供能力，其他模块可通过
`capability_models<Module, T>` 为同一类型族提供不同 Contract。集成头用
`capability_modules<T>` 选定模块。凡会实例化该类型原生描述的目标都须先看见相同声明。
未注册类型支持 `resolve<T>().capability<C>()`；builtin 序列继续直接从原生类别取得操作表。

随类型登记的 `registration::type<T>(registry).capability<C>(settings).commit()` 在冻结后
通过同一查询入口读取。配置由该 registry 的类型记录持有。独立模块可用 `registration::extend_type<T>(registry).capability<C>(settings).commit()`
向既有记录增补多项能力。提交在写锁内检查冻结、目标和已有键；重复冲突保留原记录。可信模型也可传入具体 Ops 与配置。
`capability_list<C>` 选用 Contract 的默认 Traits，`capability_binding<C, Traits>` 指定适配；
`provides<C, Model>` 可直接提供 Model。六项具有原生模型的能力支持显式 Traits，生成的绑定进入对应的 builtin 槽。
Facade 和 View 保活冻结元数据，
目标对象由调用方保活；跨目标的类型键遵循同工具链、同 ABI 及相同类型定义的约定。
完整的双模块模板适配和实例调用见[跨目标夹具](../../tests/engine/meta/capability_fixture.hpp)
与[能力测试](../../tests/engine/meta/type_ops_test.cpp)。

### 元素类型与枚举项

`type` 不再提供 element_type/enum_entries。sequence、associative、optional、reference
capability 提供 element_type()，分别返回序列元素、映射值、可选值、引用声明目标的类型。
查询前检查能力；variant 不提供该方法，它有多个分支，仍通过 cap::variant::alternative(i) 查询。

```cpp
auto enumeration = type.capability<meta::cap::enumeration>();
if (enumeration) {
  auto choices = enumeration.entries();
  // choices 借用已注册枚举项；须保活 enumeration 或其注册表。
}
```

未注册原生枚举的能力有效，但 entries() 为空；非枚举返回空能力，其 entries() 也为空。
类型身份与注册状态仍通过 type 查询。编辑器下拉框及枚举名称编解码共用该条目来源。

### 能力头文件依赖

`meta/cap/<能力名>.hpp` 提供类型外观及适用的实例视图。对于 sequence、associative、optional、
reference、variant 和 representation，调用头与同目录下的 `<能力名>/model.hpp` 分别依赖
`<能力名>/contract.hpp`。Contract 负责能力身份及 Ops 布局，模型头负责 Traits、标准类型适配和 Ops 生成。
例如，编辑器访问已擦除的序列包含 `meta/cap/sequence.hpp`，为自定义容器提供序列适配则包含
`meta/cap/sequence/model.hpp`。object 和 enumeration 各自保留单头，元数据由类型描述提供。
`type.hpp` 和 `instance.hpp` 分别提供类型句柄和借用句柄。查询具体能力时包含其领域头。
将原生对象转为借用时包含 `meta/view.hpp`，从 C++ 类型取得描述符时包含 `meta/resolve.hpp`。
这两个模板入口通过 `type_ops` 装配内置模型，已擦除的句柄可以独立使用。
对象字段、构造和枚举项从当前类型的冻结注册记录读取。

### 对象字段能力

对象专属字段查询通过 `type.capability<meta::cap::object>()` 获取；type 不再提供
properties/find_property，instance 不再提供 properties/member。

```cpp
#include <gneiss/engine/core/meta/cap/object.hpp>

auto fields = type.capability<meta::cap::object>();
for (auto field : fields.properties()) {
  // 字段范围保活注册表。
}
auto object = source.capability<meta::cap::object>();
if (object) {
  auto position = object->member("position");
  // position 包装 value_ref 或 const_value_ref，沿用源实例的可写性。
}
```

未注册原生对象的能力有效，但字段为空；非对象或无效类型返回空能力，字段查询安全返回空。
能力绑定检查实例类型及注册表上下文、存储和可写性。对象视图不拥有宿主；普通结构体无需
继承 meta::object。只读成员和受约束 setter 的原有规则保持不变。
所有能力统一位于 meta::cap；枚举命名为 enumeration，避免 C++ enum 关键字。

### 实例与类型信息

实例通过 `type()` 暴露类型信息，身份与分类统一从 `type().id()`、`type().guid()`、
`type().kind()` 和 `type().scalar_kind()` 查询。`instance.capability<C>()` 保留，
因为它将类型能力绑定到实际借用对象。引用视图的 `actual_type()` 直接返回 `meta::type`。
属性的 `type()` 表示字段类型，`declaring_type()` 表示最初声明该字段的类型，继承不会改变声明归属。

`assign(const_instance)` 复制来源，`move_from(instance)` 允许移动可直接写入的来源对象。
自移动不改变对象；来源类型不匹配返回 invalid_argument，缺少直接可写存储返回 unsupported。
受 setter 约束的属性位置通过 `set(const_instance)` 替换，输入由调用方持有。

## 属性路径读写与内部候选

type_ops 管理原生类型的构造、析构与复制；property_ops 管理宿主属性的 getter/setter。
instance 借用实际对象，value_ref 保存宿主及属性或索引的定位信息。按值读取产生的对象由 any 持有。

调用方直接表达操作：

~~~cpp
auto root = meta::view(registry, object);
property_path path{property_id{1}, property_id{2}};
auto current = meta::read_path(root.as_const(), path);
auto status = meta::write_path(root, path, value{std::int64_t{7}});
~~~

read_path 返回 value，支持的叶值范围与 read_value 相同；不引入任意 C++ 拥有型容器。
write_path 穿过受约束属性时直接编辑 getter 产生的拥有值，借用来源则先复制候选。成功后逐层经 setter 写回，保留未修改字段。
路径错误、转换错误、getter/setter 失败沿调用链返回；内部修改失败不调用外层 setter。
受保护的借用值缺少复制能力时局部修改返回 unsupported；整项 `set()` 仍可使用原生值。
persistent 参数沿用 resolve_path 规则，拒绝可变序列的位置索引。

resolve_path 返回末端值位置。中间步骤要求稳定借用，穿过按值 getter 时可使用 read_path/write_path。
JSON 与 value 快照在私有协议内同步读取计算属性；完整解码使用默认候选，
缺失字段遵循默认值规则，与保留其他字段的路径修改区别明确。

复制遵循 C++ 语义，ref 仍共享目标，不是递归深拷贝；不承诺跨属性或任意回调副作用的事务。

### 只读与可写访问命名

借用类型采用 `const_instance/instance`、`const_xxx_view/xxx_view`。操作表的函数指针不能重载，
采用 `const_at/at`、`const_find/find`、`const_get/get`、`const_borrow/borrow` 区分只读与可写槽位。
可写槽位可以为空，不据只读能力推断可写能力。自定义 `sequence_traits` 和 `associative_traits`
分别通过 `at(const T&, index)/at(T&, index)`、`find(const T&, key)/find(T&, key)` 重载提供能力；
可写重载必须返回 `element*`，仅提供只读重载不会被识别为可写。
