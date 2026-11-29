<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 序列化核心对象与实现设计

本文描述 Gneiss 在 `3f784eaf` 的引擎内部 C++20 序列化实现。第 9 节的文件位置已按 PLAN-134 阶段 C 更新。用伪 C++ 展示主要声明，省略导出宏、重复重载和部分限定符。文中 `s` 表示 `gneiss::serialization`，`m` 表示 `gneiss::meta`。`result<T, diagnostic>` 成功时携带 T，失败时携带拥有错误位置和消息的诊断。

## 1. 从一次保存选择入口

同一盏灯可以产生两种数据。保存作者文件时，JSON 使用注册字段名，例如 `{"intensity":2.5}`；保存编辑器撤销状态时，快照记录灯的类型 GUID、亮度的字段 ID 和数值。两条路径都通过 Meta 读取宿主、遵守属性访问器和字段保存策略。它们分别面向格式节点和 `gneiss::value` 数据树。

```text
原生左值 T ── meta::view ──► instance / const_instance
                                  │
              ┌───────────────────┴───────────────────┐
              ▼                                       ▼
       write / write_node                        capture_value
       格式无关的字段遍历                          按原生结构捕获
              ▼                                       ▼
       writer 拥有节点                            value 拥有快照
              ▼                                       │
       JSON 后端输出文本或字节                       apply_value / restore_value<T>
              │                                       │
       JSON 解析 → reader → read_into / decode<T>      │
              └───────────────────┬───────────────────┘
                                  ▼
                          已有目标或独立候选
```

调用方已知 T 且需要采用一份完整新数据时，用 `json::decode<T>` 或 `restore_value<T>`，成功后再替换现有对象。编辑器已持有选中字段的位置时，可直接向该 `value_ref` 读取 JSON。自定义文件格式要复用字段遍历时，则实现 reader/writer 或调用子节点入口。持久文件的格式名、版本、大小限制及迁移规则由文件所属模块定义；普通反射 JSON 只处理内容。

## 2. 调用上下文、临时状态与诊断

```cpp
struct diagnostic {
    size_t byte_offset;       // JSON 语法错误可携带解析器报告的位置
    string path;              // 字段、元素或快照节点的位置
    string message;
    gneiss::error error;
};

class context_base {          // 内部公共基类
    meta::registry_ref registry_;
    bool use_default_;
    size_t maximum_depth_;    // 默认 64
    mutable operation_state* state_;
public:
    result<meta::registry_ref> registry() const;
    size_t maximum_depth() const;
    string_view property_path() const;
};

class write_context : public context_base {
public:
    write_context();
    explicit write_context(size_t maximum_depth);
    explicit write_context(meta::registry_ref, size_t maximum_depth = 64);
};
class read_context : public context_base {
    reference_resolver* references_;   // 借用，须覆盖本次解码
public:
    read_context();
    explicit read_context(size_t maximum_depth);
    explicit read_context(meta::registry_ref, size_t maximum_depth = 64);
    explicit read_context(reference_resolver&);
    reference_resolver* references() const;
};

struct operation_state {
    unordered_set<const void*> active; // 正在展开的引用地址，用于检测当前路径的环
    reader* input;                     // 当前借用的输入后端
    size_t depth;
    string path;
};
```

默认构造的上下文使用默认注册表。显式传空表会得到 invalid_handle；显式上下文与已有实例或位置来自不同表会得到 invalid_argument。无上下文的实例入口沿用实例的表，有类型的默认入口选用默认表。使用独立 Schema 的宿主应在注册、创建视图和编解码时传递同一张表。当前借用 resolver 的构造重载使用默认注册表。

上下文不可复制，可以顺序复用。最外层调用由 `operation_scope` 挂接临时状态；嵌套 codec 调用可沿用当前路径、深度与 reader。返回时作用域恢复先前状态，回调内的 `property_path()` 是同步借用。并发操作各建上下文；活动引用集合只覆盖当前递归链，因此兄弟字段引用同一对象与引用回到祖先有不同结果。

## 3. reader 与 writer：节点如何跨过格式边界

```cpp
class reader {
public:
    using node = const void*;
    struct cursor { size_t index, count; node current, owner; };
    struct entry  { string_view key; node data; explicit operator bool() const; };
    // 以下操作由具体格式后端实现。
    node root() const;
    bool is_object(node) const;
    bool is_array(node) const;
    bool is_null(node) const;
    bool is_string(node) const;
    string_view string(node) const;
    size_t size(node) const;
    node member(node object, string_view key) const;
    cursor iterate(node container) const;
    node next_element(cursor&) const;
    entry next_member(cursor&) const;
    result<value, diagnostic> scalar(node, value_kind expected) const;
};

class writer {
public:
    using node = void*;
    node object();
    node array();
    node null();
    node string(string_view);
    result<node, diagnostic> scalar(const value&);
    bool member(node object, string_view key, node child);
    bool append(node array, node child);
    bool is_object(node) const;
    bool is_null(node) const;
    bool root(node completed);
};
```

两者都是虚接口。reader 负责判断节点形状、按键访问或以游标迭代，并按期望的 `value_kind` 读取标量。键、字符串视图和节点借用输入后端。writer 先创建节点，再挂到对象或数组，最后发布根；节点只对创建它的 writer 有效。写入失败时后端可能已分配部分节点，回收责任仍归后端。

JSON 的 reader 直接访问已解析的 yyjson 文档，writer 在可变文档中造节点，最后输出拥有的字节或字符串。共享遍历层只依赖上述节点协议。这里的 writer 可先建子节点再挂接，接口假定后端能保有这些节点。

## 4. 编解码入口与对象构造

以下声明以 `R<T>` 简写 `result<T, diagnostic>`，以 `bytes` 简写 `span<const byte>`。

```cpp
// 格式无关入口
R<void> write(const write_context&, const meta::const_instance&, writer&);
R<writer::node> write_node(const write_context&, const meta::const_instance&, writer&);
R<void> read_into(const read_context&, reader&, const meta::instance&);
R<void> read_into(const read_context&, reader&, reader::node, const meta::instance&);
R<ref<void>> decode_object(const read_context&, type_id, reader&);
R<ref<void>> decode_object(const read_context&, type_id, reader&, reader::node);
template<class T> R<T> decode(const read_context&, reader&);
template<class T> R<T> decode(const read_context&, reader&, reader::node);

namespace json {
    template<class T> R<string> encode(const write_context&, const T&);
    template<class T> R<vector<byte>> encode_bytes(const write_context&, const T&);
    template<class T> R<T> decode(const read_context&, string_view);
    template<class T> R<T> decode(const read_context&, bytes);
    R<vector<byte>> encode_instance(const write_context&, const meta::const_instance&);
    R<void> read_into(const read_context&, const meta::instance&, bytes);
    R<void> read_into(const read_context&, const meta::value_ref&, bytes);
    R<vector<byte>> encode_object(const write_context&, type_id, const void*);
    R<ref<void>> decode_object(const read_context&, type_id, bytes);
}
```

`write_node` 将节点交给外层 codec，`write` 还会调用 `writer.root`。已擦除 C++ 类型时优先传带上下文的实例；选择 `encode_object(type_id, address)` 时，调用者须保证实际对象和类型参数匹配。动态解码成功后 `ref<void>` 保活构造出的实例。

**解码到哪里**决定了失败边界。`decode<T>` 对可默认构造的非对象类型等分支先建 T 候选，再向候选读取。注册对象通过注册的对象构造/内容解码路径取得拥有值。未登记但具有静态表示能力的类型还可经表示转换构造；其中不能默认构造的 T 可在转换回调中取得候选。向已有 instance 的 `read_into` 会按遍历顺序更新，后续字段失败可能留下先前更新。向计算属性读取时，遍历层可以准备候选再经 setter 写回；单个 setter 的提交边界不能扩大为整个文档的事务。

## 5. 类型与字段策略

策略作为 Meta 元数据随相应注册记录发布。读取一个类型的策略时临时汇集为 `type_policies`；各实例共享其类型元数据。以下回调中的地址和节点只在所属对象、上下文及后端有效期间使用。

```cpp
struct content_codec {
    R<writer::node> (*encode)(const write_context&, writer&, const void* object);
    R<ref<void>> (*decode)(const read_context&, reader&, reader::node);
};
struct reference_policy {
    R<writer::node> (*encode)(const write_context&, writer&, const void* object);
    R<ref<void>> (*decode)(const read_context&, reader&, reader::node);
    bool polymorphic = false;
    result<asset_reference_value> (*capture)(guid type, const void* object);
};
struct field_policy {
    bool save = true;
    bool required = false;
    bool enum_name = false;
    optional<reference_policy> reference;
};
struct object_policy     { bool reject_unknown_fields = false; };
struct validation_policy { diagnostic (*validate)(const void* object); };
struct type_policies {
    content_codec content;
    reference_policy reference;
    object_policy object;
    validation_policy validation;
};
```

- **普通字段**以注册名称读写。字段遍历跳过 `save=false` 或不具备写入能力的字段；要保存的字段还需要有可读值。缺失可选字段通常保留目标已有值或候选默认值；`required=true` 要求字段可保存、可写且输入中存在。重复属性名会报错。`reject_unknown_fields` 控制未知字段，`enum_name` 仅适用于直接枚举字段。
- **对象内容**可通过 `.extend(s::codec<Encode, Decode>)` 适配。回调按方向提供，普通注册对象缺少相应方向时可回到字段遍历。对有 Meta 表示能力的对象，编码优先采用该表示；内容 codec 的对象编码结果须为对象节点。业务校验可通过 `.extend(s::validation<Validate>)` 登记；注册的对象验证与更外层的文件或业务采用规则各有作用域。
- **容器**沿 Meta 能力展开：序列按元素顺序，映射按字符串键，optional 按是否有值，variant 按注册标签与活动分支。JSON 变体使用 `{"$kind":标签,"$content":内容}`。缺少文件标签时，内存里仍能访问活动分支，但变体格式编码返回 unsupported。

## 6. 引用的内容、身份与恢复

例如两个字段都持有同一种纹理引用，一个需要保存外部身份，另一个希望保存内嵌对象。可以把外部策略登记在被引用的纹理类型上，只给第二个直接引用字段提供空的 `reference_policy{}`。这里“显式空策略”和“未设置字段覆盖”有不同效果。修改引用目标对象自己的内容格式则使用 `content_codec`，它作用在另一层。

```cpp
class reference_resolver {
public:
    virtual bool collecting() const noexcept; // 默认 false
    virtual R<ref<void>> resolve(type_id declared, string_view uri, string_view path) = 0;
};

namespace cap {
    struct reference_snapshot {
        struct ops_type {
            result<asset_reference_value> (*capture)(guid type, const void* object);
        };
        // 对应 View 的 capture() 返回目标的持久身份
    };
}
```

一处引用有两个问题：如何编码该引用，以及是否需要展开被引用对象。直接引用字段可覆盖目标类型的引用策略；没有覆盖时选择目标类型的策略；两者均无特殊策略时按内容内嵌。空引用由框架处理。字段覆盖仅作用于直接引用字段，容器中的引用遵循元素类型的策略。

普通内嵌对象递归编码。启用多态内嵌时，JSON 信封携带 `$type_guid` 和 `$content`，读取时查询实际类型、校验继承关系并调整基类地址。循环内嵌会报错。外部引用可以由专用回调编码身份，在读取时经 resolver 绑定。收集阶段 resolver 可以只记录需求并返回空引用，调用方应丢弃该轮临时对象；绑定阶段应返回与声明类型相符的引用，加载调度由外层负责。

在数据快照路径上，显式引用策略的 `capture` 或目标提供的 `serialization::cap::reference_snapshot` 可提取 `asset_reference_value{type, uri}`。字段显式覆盖会屏蔽目标的默认快照能力。持久身份与运行时强引用有不同的寿命：保存快照不会因保存了一个外部身份而保活其资源。

## 7. 快照的捕获、应用与替换

```cpp
R<gneiss::value> capture_value(const write_context&, const meta::const_instance&);
R<gneiss::value> capture_value(const write_context&, const meta::const_value_ref&);
template<class T> R<gneiss::value> capture_value(const write_context&, const T&);

diagnostic apply_value(const read_context&, const meta::instance& target, const gneiss::value&);
template<class T> R<T> restore_value(const read_context&, const gneiss::value&);
```

捕获可以从完整对象或 getter/代理元素的位置开始。内部 `capture_state` 携带上下文、活动引用集合与首个失败诊断。对象产生 `record_value`，包含类型 GUID 和一组 `{字段 ID, value}`；序列产生有序元素并可携带元素身份，映射保存键值项，optional 和 variant 保存各自的结构。返回前校验持久数据树。自定义 JSON codec 的字节表示不会自动成为该类型的快照；对象快照还需要可捕获的字段或适用的引用策略。

恢复先校验输入树，再用 `restore_state` 将节点匹配到目标。记录的类型 GUID 必须匹配，字段 ID 必须有效且不重复，可保存且可写的字段必须齐全。因此 JSON 中允许缺省的普通字段，在完整记录快照中也可能是必需的。`apply_value` 直接写目标，调用后检查 `diagnostic.error`；`restore_value<T>` 在内部建立 `T candidate{}`，成功才返回，要求 T 可按此方式构造。快照字段路径使用 `/properties/字段ID`，与 JSON 诊断中的字段名称区分。

## 8. 常规用法：保存灯光，恢复编辑状态

下面的调用片段共用一张独立注册表。灯光的亮度字段 ID 为 1，文件字段名为 intensity，缺少它会拒绝解码。工作流以伪 C++ 表示，`require_ok` 表示检查 error，`take_or_report` 表示失败即向调用方返回诊断，成功则取出结果；两者为本文简记。

```cpp
struct lamp {
    static constexpr auto type_guid = guid::literal("02d782b3-c1be-42f4-9646-d7a41b474617");
    float intensity = 1.0f;
};

auto r = m::create_registry();
require_ok(s::register_builtin_types(r));
require_ok(m::registration::type<lamp>(r)
    .name("lamp")
    .metadata(s::object_policy{.reject_unknown_fields = true})
    .property<&lamp::intensity>(property_id{1}, "intensity")(s::field_policy{.required = true})
    .commit());
require_ok(m::freeze(r));
s::write_context out{r};
s::read_context in{r};
lamp current{2.5f};
```

**保存与加载。** 文本输出可直接交给 UI 或文件层；需要拥有的字节数组可改用 `encode_bytes`。采用返回独立候选的读取接口，只有成功时才修改正在使用的灯光。

```cpp
auto text = take_or_report(s::json::encode(out, current));      // {"intensity":2.5}
auto loaded = s::json::decode<lamp>(in, text);
if (!loaded) return loaded.error();                            // diagnostic
current = std::move(*loaded);
```

**撤销与单字段编辑。** 先捕获完整记录，读取用户输入时只定位选中的字段。读取字段使用一段 JSON 值，例如数字 `4.0`。整灯快照始终保留字段 ID 1 的旧值。

```cpp
auto before = take_or_report(s::capture_value(out, current));
auto host = m::view(r, current);
auto fields = take_or_report(host.capability<m::cap::object>());
auto slot = take_or_report(fields.member(property_id{1}));
std::string_view input = "4.0";
take_or_report(s::json::read_into(in, slot, std::as_bytes(std::span{input.data(), input.size()})));

auto undo = s::restore_value<lamp>(in, before);
if (!undo) return undo.error();
current = std::move(*undo);                                    // intensity 恢复为 2.5
```

**诊断。** 对上述类型，解析损坏的 JSON 时查看 `byte_offset` 和 `message`；合法 JSON `{}` 缺少必填字段时，检查 `error == invalid_argument` 与 `path == "/intensity"`；输入带额外字段则由严格对象策略拒绝。若输入来自 Inspector 的 getter/setter 属性，可继续使用位置入口，让 Meta 在候选解码成功后经 setter 提交。领域 setter 可以拒绝候选，其错误继续向上传递。

**扩展。** 若灯光还要拒绝负亮度，可在登记 lamp 的 builder 上、commit 前附加类型验证。适配器从 builder 推导 lamp，回调接收只读原生对象。字段的必填规则负责发现缺项，对象校验负责判断已经读到的值是否合法。

```cpp
gneiss::error validate_lamp(const lamp& light) {
    return light.intensity >= 0 ? gneiss::error::success : gneiss::error::invalid_argument;
}
// 在上例的同一次类型登记中增加
builder.extend(s::validation<validate_lamp>);
```

## 9. 文件结构与依赖方向

```text
engine/serialization/include/gneiss/serialization/
  context.hpp, diagnostic.hpp        调用方向、注册表、解析器和错误位置
  reader.hpp, writer.hpp             格式节点的抽象接口
  serialization.hpp                 共享根/子节点入口、动态与有类型对象解码
  detail/typed_decode.hpp            有类型候选的构造与分派
  policy.hpp, reference_snapshot.hpp 字段/类型扩展、外部身份快照能力
  value.hpp                         原生实例与通用数据快照互转
  json.hpp                          JSON 文本与字节入口
  builtin_registration.hpp          内置类型和持久化策略的登记入口

engine/serialization/src/
  context.cpp, detail/context_access.hpp   每次调用的临时状态与作用域
  serialization.cpp                       后端与注册表检查、根入口协调
  traversal.cpp, detail/traversal.hpp      字段、容器、引用、构造及路径诊断
  value.cpp                               快照捕获、引用身份与恢复
  json/json.cpp, json/json_adapter.hpp        yyjson 后端、子树及根字段适配
  builtin_registration.cpp, math_registration.cpp   内置数据和数学类型登记
```

共享序列化层依赖 Meta 的类型、能力和属性位置。JSON 后端依赖共享节点协议并管理 yyjson 文档。文件层可以在最外层增加版本信封与业务校验，资产系统可以提供外部引用的身份和解析器；这些职责无需写进类型注册表的核心实现。
