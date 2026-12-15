<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Core/Base 基础对象与实现设计

本文描述提交 `931ae5c4` 中引擎内部 C++20 模块 `core/base` 的实现。以加载一个场景组件为例：文件里的组件身份可以用 `guid` 表达，进程里识别其 C++ 类型可以用 `type_id`，加载操作用 `result<T>` 返回成功值或失败原因，多个消费者用 `ref<T>` 共享对象的寿命。Base 提供这些基础语义；类型有哪些属性、资产从哪里加载、渲染资源何时销毁，分别由更上层的模块负责。

以下用伪 C++ 摘录主要接口和内部字段。省略导出标记、部分约束与修饰符，字段按职责排列。示例默认使用 `gneiss` 命名空间。

## 1. 文件与链接边界

```text
engine/include/gneiss/engine/core/base/
  error.hpp                      状态码、静态诊断文本、进程致命出口
  result.hpp                     有值与无值的结果模板
  assert.hpp                     不变量、调试断言、panic
  ref.hpp                        共享所有权与别名借用
  guid.hpp                       16 字节身份、编译期字面量、运行期文本转换
  type_id.hpp                    进程内原生类型键
  detail/compiler_type_name.hpp  从编译器签名提取类型去重键
  string_name.hpp                名称驻留与查找
  rid.hpp                        服务资源句柄的基础整数类型
  sha256.hpp                     单次与增量摘要
  utf8.hpp、path.hpp             字节编码、相对路径与文件 URI 校验
  frame_time.hpp                 单帧的应用时间快照
  export.hpp                     Base 自身的符号可见性

engine/src/core/base/
  CMakeLists.txt                 构建 gneiss_base，别名 gneiss::base
  error.cpp、fatal.cpp           错误码映射、异常分类与终止处理
  guid.cpp、sha256.cpp           GUID 生成与格式化、摘要计算
  type_id.cpp、string_name.cpp   类型身份表、名称池各自的唯一存储
```

共享构建时，使用同一份 Base 动态库的引擎与宿主会访问同一份类型身份表和名称池。模板在调用处实例化，首次登记进入库内的函数。若将 Base 分别静态链接进多个独立模块，不能据此假定它们共享一份表。`GNEISS_BASE_API` 在 Windows 共享构建区分导入与导出，在支持可见性属性的平台标记导出，在静态构建展开为空。这些 C++ 类型用于引擎内部调用。

## 2. 状态与结果

```cpp
class error {
  int32_t code_ = -1;
public:
  error();
  explicit error(int32_t code);
  bool ok() const;                    // code_ >= 0
  bool failed() const;
  int32_t code() const;
  string_view message() const;        // 借用静态英文文本
};
const char* error_message(error);

template<class T, class E = error> class result {
  variant<T, E> storage_;
public:
  result(const T&);                   // T 可以复制时提供
  result(T&&);
  result(E failure);
  bool has_value() const;
  bool ok() const;
  bool failed() const;
  explicit operator bool() const;
  T& operator*() &;                   // 也支持 const& 与 && 取值
  T* operator->();                    // 另有 const 版本
  E& error() &;                       // 也支持 const& 与 && 取错
};

template<class E> class result<void, E> { variant<monostate, E> storage_; };
template<> class result<void> { gneiss::error status_; };
```

`error{}` 默认是 `unknown`。`success` 为 0；从 −1 到 −13 依次是 `unknown`、`invalid_argument`、`invalid_handle`、`out_of_memory`、`unsupported`、`initialization_failed`、`dependency_failed`、`invalid_state`、`not_ready`、`internal`、`not_found`、`io`、`cancelled`。显式导入的整数保留原值，未收录的码返回文本 `unrecognized result`。调用方用 `ok()` 判断正负，用具体常量判断失败原因。

`result<T, E>` 自身就地存储当前分支，失败时无需构造 `T`。值和错误的类型必须不同，`T` 不能是引用。成功后才可解引用，失败后才可调 `error()`。对有值结果，用 `error::success` 构造失败分支属于调用错误：启用标准断言时触发断言，关闭断言时改存 `internal`。

两个无值特化都支持默认构造成功、布尔检查和读取失败原因。`result<void>` 直接按传入状态码的正负判断；`result<void, E>` 默认只构造空成功分支，一旦传入自定义诊断就构造失败分支。

```cpp
result<guid> required_guid(std::string_view text) {
  auto id = guid::parse(text);
  if (!id || id->is_nil())
    return error::invalid_argument;
  return *id;
}
```

这里的两次检查分别处理文本格式错误和业务上缺少身份。格式正确的全零 GUID 可以成功解析。

## 3. 强引用与服务句柄

```cpp
template<class T> class ref {
  shared_ptr<T> value_;
public:
  ref();
  explicit ref(shared_ptr<T>);
  // 支持复制、移动，以及 U* 可转换为 T* 时从 ref<U> 转换
  T* get() const;
  T* operator->() const;
  T& operator*() const;               // T 非 void 时
  explicit operator bool() const;
  void reset();
  long use_count() const;
  const shared_ptr<T>& shared() const;
  template<class U> ref<U> alias(U* pointer) const;
};
template<class T, class... Args> ref<T> make_ref(Args&&...);

using rid = uint64_t;
constexpr rid null_rid = 0;
```

`make_ref<T>` 用 `make_shared` 创建对象，分配与构造异常可到达调用边界。`ref` 的复制、类型转换和 `shared()` 互操作都沿用原控制块。最后一份拥有引用释放时，由释放线程调用控制块的删除器；需要在服务线程销毁的后端资源由相应删除器安排。`get()` 借出地址，跨操作保活需要持有引用。引用计数管理的是寿命，对象数据的并发读写仍由使用者协调。`use_count()` 供缓存策略观察，不能作为取得独占写权限的依据。

```cpp
struct part { int weight; };
struct bundle { part fixed; };
auto owner = make_ref<bundle>();
ref<const part> selected = owner.alias(&owner->fixed);
owner.reset();
int weight = selected->weight;        // selected 保活整个 bundle
```

`alias` 在拥有者为空或传入空指针时返回空引用。调用方必须保证指向的子对象随拥有者持续有效。例如容器重新分配后，持有容器的控制块也无法保住旧元素地址。

`rid` 可以按值复制，复制和清零都不改变资源寿命。非零只说明具有一个句柄值；槽位是否仍有效、代次和资源种类是否匹配、是否属于本服务，要在服务的资源表中判断。Base 层的别名没有区分各类服务句柄的类型系统。

## 4. 三种身份的表示与查找

### 4.1 可持久化身份 `guid`

```cpp
class guid {
  array<uint8_t, 16> bytes_{};
public:
  static guid nil();
  static guid from_bytes(byte_array);
  static guid generate();
  static optional<guid> parse(string_view);
  static consteval guid literal(string_view);
  const byte_array& bytes() const;
  bool is_nil() const;
  explicit operator bool() const;
  string string() const;
};
struct guid_hash { size_t operator()(const guid&) const; };
```

默认构造得到全零值。`parse` 接受 36 字符的 `8-4-4-4-12` 十六进制文本，大小写均可；它检查格式，可以读取多种版本的 UUID。`literal` 对固定标识执行编译期解析，格式错误导致编译失败。`generate` 读取随机源并设置 UUID v4 的版本位和变体位，随机源失败可抛异常。`string()` 输出带连字符的小写文本。相等和排序按 16 字节标准顺序，`guid_hash` 供无序容器使用。

### 4.2 原生类型键 `type_id`

```cpp
class type_id {
  uint64_t value_{};
public:
  explicit type_id(uint64_t);
  uint64_t value() const;
  explicit operator bool() const;
};
template<class T> type_id runtime_type_of();

struct identity_table {               // Base 内部
  mutex mutex;
  map<string, type_id, less<>> by_name;
};
```

`runtime_type_of<T>()` 去掉顶层 cv/ref，遇到 `void` 返回零。其余类型从编译器签名提取名称，用该模板实例的局部静态变量缓存 ID。首次查询在 Base 的表中加锁，以完整名称查重；新名称被复制到表中，分配从 1 开始的编号。后续命中局部缓存时无需再查表。

例如 `runtime_type_of<const Mesh&>() == runtime_type_of<Mesh>()`。编号取决于本次登记顺序，只在当前 Base 存续期间使用。跨模块共享身份要求一致的工具链、ABI 和命名类型定义。匿名和局部类型没有跨模块身份保证，同名类型的布局也不会由身份表验证。此查询约定为 `noexcept`，非法内部名称、分配失败和编号耗尽会终止进程。

### 4.3 驻留名称 `string_name`

```cpp
class string_name {
  const entry_t* entry_ = nullptr;
public:
  string_name();
  explicit string_name(const char*);
  explicit string_name(string_view);   // 另支持 std::string 和 nullptr
  static string_name invalid();
  static optional<string_name> find(string_view);
  bool empty() const;
  explicit operator bool() const;
  string_view view() const;
  string to_string() const;
};
struct entry_t { const string text; };
class string_name_table {
  mutex mutex_;
  map<string_view, unique_ptr<entry_t>, less<>> entries_by_text_;
};
```

用非空文本构造时，名称池在锁内查找，未命中才复制文本到独立条目。索引键借用条目的不可变文本，每个条目一直保留到 Base 卸载。`find` 只查询，未命中返回 `nullopt`，适合处理来自外部的候选字段名。空文本或空指针构造无效名称，`find("")` 返回空结果。构造与查找可并发，分配异常由调用方处理。

两个 `string_name` 直接比较条目指针，`string_name_hash` 和对应的 `std::hash` 也使用该指针；与 `string_view` 比较时按文本内容。`view()` 借用池中的文本，`to_string()` 返回独立副本。需要写文件或传给另一个进程时，保存名称文本即可在对端重新驻留。

## 5. 内容摘要、路径与时间

```cpp
using sha256_digest = array<byte, 32>;
sha256_digest sha256(span<const byte> bytes);
class sha256_builder {
  array<uint32_t, 8> state_;
  array<byte, 64> pending_;
  size_t pending_size_;
  uint64_t byte_count_;
public:
  void update(span<const byte>);
  sha256_digest digest() const;
};

namespace utf8  { bool is_valid(string_view text); }
namespace paths {
  bool valid_file_path(string_view path);
  bool valid_file_uri(string_view uri);
}
struct frame_time {
  uint64_t frame_index{};
  uint64_t delta_ns{};
  uint64_t elapsed_ns{};
};
```

**摘要。** 完整缓冲可以直接传给 `sha256`。分块读取时，`update` 推进压缩状态并保存不足 64 字节的尾部；`digest() const` 在状态副本上完成填充和长度编码，返回 32 字节。两种入口均无堆分配。

```cpp
sha256_builder hash;
hash.update(first_chunk);
auto prefix = hash.digest();
hash.update(second_chunk);
auto complete = hash.digest();        // 对应两段字节依次拼接后的内容
```

**路径。** `utf8::is_valid` 接受空串和 NUL，拒绝截断、多余续字节、过长编码、代理码点及超出 Unicode 范围的码点。`valid_file_path` 再检查路由语法，拒绝控制字符（含 NUL 和 DEL）、反斜杠、百分号、问号、井号、冒号、开头的斜杠、内部空段和精确的 `.`、`..` 段。它直接检查输入字节，不做百分号解码或文件系统访问。

当前 `valid_file_path("")` 和 `valid_file_path("textures/")` 都返回真，而 `valid_file_path("textures//a")` 返回假。`valid_file_uri` 要求非空的小写 ASCII 字母 scheme、`://` 和通过上述校验的路径，因此 `asset://` 也能通过语法检查。写入具体文件时还需检查目标非空且指向文件；scheme 是否已挂载、文件是否存在由相应服务判断。

**时间。** `frame_time` 是一次主循环的只读使用快照。三个值依次表示帧序号、本帧时间增量和累计应用时间，后两者均以纳秒计。数据由宿主传入系统；模拟暂停期间，应用时间仍可推进。

## 6. 可恢复失败、断言与进程终止

```cpp
GNEISS_ASSERT(expr, ...);             // 各配置检查不变量
GNEISS_DEBUG_ASSERT(expr, ...);       // NDEBUG 时不求值
GNEISS_PANIC(...);

enum class fatal_reason { out_of_memory, unhandled_exception };
[[noreturn]] void fatal(fatal_reason) noexcept;
[[noreturn]] void fatal_current_exception() noexcept;
void install_fatal_handler() noexcept;
```

解析用户输入失败可通过 `error` 或 `result` 回到调用方。断言服务于内部不变量，调试断言中的表达式与诊断参数不能承担必要副作用。桌面宏封装 libassert，使用目标私有链接相应依赖；Web 实现输出表达式和源码位置后调用 `abort`。

自有宿主可以在入口调用 `install_fatal_handler()`，它通过 `std::set_terminate` 安装进程级处理器。`fatal_current_exception()` 把当前的 `std::bad_alloc` 归入内存耗尽，其他异常或没有活动异常时归入未处理异常。`fatal` 尽力直接写标准错误流，随后调用 `std::_Exit`。这条路径不会运行析构、日志回调或文档保存；正常关闭和资源回收应在可恢复的执行路径上完成。
