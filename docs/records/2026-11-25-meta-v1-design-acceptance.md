<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Meta 两份 V1 草案实施验收

实现提交 `7e5a1560`，平台入口提交 `9f95b5a7`。下列验证覆盖两者组合后的生产代码。本文只记录设计和本地验证状态。

本记录按[值访问草案](../design/meta-value-access-v1.md)和[开放能力草案](../design/meta-capability-v1.md)核对行为。此前的[值位置迁移](2026-11-25-plan131-meta-value-access.md)和[跨模块绑定](2026-11-25-meta-capability-access.md)记录各自候选。当前行为以[反射参考](../reference/reflection.md)为准。

## 值访问

| 草案章节 | 实现与验收入口 | 调用方可以依赖的行为 |
| --- | --- | --- |
| §2–3 共享权限与实例 | [instance](../../engine/include/gneiss/engine/core/meta/instance.hpp)、[实例用例](../../tests/engine/meta/instance_test.cpp) | `view(registry, lvalue)` 借用实际地址。只允许可写到只读的隐式转换。精确 cast 检查 C++ 类型身份。 |
| §4 原生值 | [any](../../engine/include/gneiss/engine/core/meta/any.hpp)、[存储与析构](../../engine/src/core/meta/any.cpp) | 借用、只读借用、独占拥有和空值可区分。make 按参直接构造，generate 接受精确返回 T 的工厂并支持不可移动对象。clone 显式复制，移动后源变空。构造与复制的 C++ 异常向调用者传播。 |
| §5 逻辑位置 | [value_ref](../../engine/include/gneiss/engine/core/meta/value_ref.hpp)、[实例用例](../../tests/engine/meta/instance_test.cpp) | 位置保存宿主及有限定位信息。get 产生只读借用或拥有值，copy 产生独立值。modify 允许就地编辑，modify_copy 的回调成功后才写回。 |
| §6 属性 | [属性入口](../../engine/include/gneiss/engine/core/meta/property.hpp)、[注册](../../engine/include/gneiss/engine/core/meta/registration.hpp) | 属性和绑定位置采用同一读写/借用规则。按值 getter、只读引用、显式可写借用和只写 setter 均可表达。只读成员可以在可写宿主中定位。set 尊重 setter 的错误。 |
| §7 代理序列 | [序列操作](../../engine/include/gneiss/engine/core/meta/cap/sequence.hpp)、[容器用例](../../tests/engine/meta/container_test.cpp) | element 每次按索引定位。普通 vector 重新分配后仍能访问该位置；缩容越界返回 not_found。位代理读出拥有的 bool，写入单个位，索取实际元素地址返回 unsupported。 |
| §8–10 能力、路径与消费者 | [路径](../../engine/src/core/meta/resolve_path.cpp)、[序列化遍历](../../engine/src/core/serialization/traversal.cpp)、[Inspector](../../editor/ui/panels/reflected_property_editor.cpp) | View 只绑定活对象。递归读取期间保活 getter 的结果。写入先改内层，再提交外层 setter；只移动的按值候选同样可用。位代理通过 JSON 与值快照往返。上下文不匹配返回 invalid_argument。 |
| §11–13 实施与验收 | [PLAN-131](../plans/PLAN-131-meta-value-access.md)、下表 | 保留项目既有 type()、view()、result 和 read_path/write_path 拼写。穷举的定位方式限于真实地址、已登记属性和序列索引，宿主须由调用者保活。 |

## 开放能力

| 草案章节 | 实现与验收入口 | 调用方可以依赖的行为 |
| --- | --- | --- |
| §2–3、5–6 Contract、Facade、View | [关联类型与绑定](../../engine/include/gneiss/engine/core/meta/cap/binding.hpp)、[两类基类](../../engine/include/gneiss/engine/core/meta/cap/type_capability.hpp) | type 负责发现，Facade 保活上下文，View 缓存已选 Ops 和配置。纯类型能力可以省略 View。可写 View 能单向降级。共享同一个 Ops 布局的两个 Contract 独立发现。 |
| §4、7 原生发现 | [原生类型操作表](../../engine/include/gneiss/engine/core/meta/ops/type_ops.hpp)、[模块夹具](../../tests/engine/meta/capability_fixture.hpp) | 模板族无需登记。支持默认 traits、显式 traits 和直接 Model。多个模块静态汇总，重复 Contract 在编译期报错。保留已确认的 builtin 直接操作表；显式序列/表示 traits 在编译期选择。仅自定义静态能力的查询函数匹配运行时 Contract 身份，无逐类型运行时列表。 |
| §8 登记 | [注册入口](../../engine/include/gneiss/engine/core/meta/registration.hpp)、[类型登记与冻结](../../engine/src/core/meta/registry.cpp)、[能力用例](../../tests/engine/meta/type_ops_test.cpp) | 初次登记和独立 extend_type 共享校验。在已有类型上暂存整批不可变 Ops 和可选配置，commit 成功才发布到本 registry 的记录。未知类型、重复、原生冲突及冻结后写入具有独立的失败用例。 |
| §9 Asset 示例 | [资产快照用例](../../tests/engine/serialization/prefab_property_override_test.cpp)、[领域快照协议](../../engine/include/gneiss/engine/core/serialization/reference_snapshot.hpp) | 项目中的 asset_ref 是 ref 的别名。模板引用槽提供原生目标类型、所有权和替换；资产模块提供具体对象到 URI 的快照能力，恢复由解析器完成。复用现有资产身份约定，Meta 保持单向依赖。 |
| §10–14 模块协议 | [跨目标能力用例](../../tests/engine/meta/type_ops_test.cpp)、[PLAN-130](../plans/PLAN-130-meta-open-capabilities.md) | 生成描述与消费描述的目标共用适配声明。测试检查跨目标类型身份、跨 registry 拒绝、两个独立配置、保活及错误传播。覆盖范围是同一 SDK/ABI。 |

## 32 字节内联存储的取舍

在同一台 Windows 机器上使用 Clang Debug 共享构建，冻结 registry、绑定属性，循环调用按值 getter 的 get()。返回对象为包含 1、8、16 个 int 的普通结构体。每种尺寸各测三轮，每轮 30,000 次。用拥有值地址是否位于 any 对象内统计外置存储次数，耗时列为三轮的中位数。测量针对本次 getter 读取路径。

| 返回值 | 全堆外置次数/轮 | 内联实现外置次数/轮 | 全堆 ns/次 | 内联实现 ns/次 |
| --- | ---: | ---: | ---: | ---: |
| 4 字节 | 30,000 | 0 | 784 | 677 |
| 32 字节 | 30,000 | 0 | 810 | 673 |
| 64 字节 | 30,000 | 30,000 | 801 | 937 |

本机构建的 sizeof(any) 从 48 增至 80 字节。小值消除了对象堆分配，64 字节样本的中位耗时增加约 17%。内联要求尺寸、对齐及无异常迁移都满足；可能抛出的移动、过度对齐和不可移动对象使用堆。32 字节保留为私有实现参数。

## 平台与失败路径

| 配置 | 本轮结果 | 实际边界 |
| --- | --- | --- |
| Windows Clang Debug 共享库 | 全量构建成功，CPU 回归 214/214 | 包含生产编辑器、Prefab、JSON、元数据、模块边界及生命周期用例。Inspector 用模拟点击产生位元素路径并修改宿主，校验相邻位。 |
| Windows Clang Debug 静态库 | 3/3 | meta-instance、meta-container、meta-type-ops；能力夹具作为独立静态目标参与链接。 |
| Windows MSVC Release 共享库 | 3/3 | 同三组，生产与消费端通过单独的 DLL/可执行文件边界。 |
| Emscripten 5.0.6、Node 22.16.0 | 3/3 | 编译生产 Base、Math、Data、Meta 和序列化代码，运行相同实例、容器和能力用例；启用异常、工作线程与栈边界检查。[构建入口](../../tests/engine/meta_web/CMakeLists.txt)及[复现命令](../guides/building.md#meta-的-webassembly-验证)。 |

- 用 Clang 单独实例化默认 sequence 贡献，编译成功。重复 Contract、禁用的显式 Traits、Traits 的 value_type 与被适配类型不一致，三项均编译失败。对显式 representation 运行双向转换，确认使用覆盖后的实现，并检查仅含 builtin 的描述没有自定义查询函数。
- 增量登记分别覆盖缺失宿主、无效原始 Ops、原生冲突、重复及冻结保护。失败批次中排在冲突前的能力也未发布。序列适配可返回写入拒绝原因，测试检查拒绝后原值。
- 拥有值覆盖构造和复制异常、过度对齐、不可移动、可能抛出移动、析构计数及右值 cast 编译期限制；路径覆盖内外两层 setter 以及只移动的按值中间对象。Web 平台另以独立进程验证 Debug/Release 各四个断言分支，检查退出状态及失败诊断。
- 此轮平台证据涵盖上述本地配置。ASan/UBSan、GPU、人工交互及远端发布矩阵未执行。版本标签与发布另见[版本计划](../plans/VER-053-0.53.0-meta-access.md)。

## 后续验收：三项能力的 Contract 统一

提交 5e43d76a 继续落实开放能力草案 §5–7 和 §13。此前实现已统一调用入口及静态适配，本次将序列和表示的 Facade 接入 type_capability_base，序列 View 接入 type_capability_view_base。领域快照使用 serialization::cap::reference_snapshot。

- [能力用例](../../tests/engine/meta/type_ops_test.cpp)用同一个受 Contract 约束的函数查询三者。普通 vector 在空 registry 下绑定并读取，只有 builtin 的类型没有自定义查询函数。跨模块 vector 通过同一个 Facade 绑定本地实例。
- 以显式 Traits 为未注册、不可默认构造的对象提供表示能力，JSON 编解码从类型查询相同绑定并完成往返。资源模块继续通过自身的 Model 提供快照，[实际资产测试](../../tests/engine/serialization/prefab_property_override_test.cpp)验证捕获和恢复。
- 独立 Clang 编译验证了单独包含 type.hpp 和快照协议头，以及通过 provides 直接指定序列 Model。重复 Contract、禁用 Traits 和 value_type 不匹配分别触发编译诊断。
- Windows Clang Debug 共享构建运行全部 CPU 回归，214/214 通过。Windows Clang Debug 静态、Windows MSVC Release 共享及 Emscripten 5.0.6/Node 的实例、容器、能力三组测试各 3/3 通过。此轮未运行 GPU、人工交互和远端发布矩阵。

## 内置能力头文件的依赖验收

Windows Clang 对 24 个头各编译一个独立翻译单元，并核对编译器列出的仓内依赖。

| 入口 | 编译器观察到的依赖 |
| --- | --- |
| `type.hpp`、`instance.hpp` | 只使用已擦除句柄时，无具体能力、原生模型或完整的 type_ops 定义。 |
| 八个 `cap/<能力名>.hpp` | 各自只含该项能力的调用接口，无原生模型。 |
| 六对 `contract.hpp` 与 `model.hpp` | 契约可单独包含；每个模型仅引入自身适配和所需契约，无具体 Facade/View 定义。 |
| `view.hpp`、`resolve.hpp` | 原生装配可见全部六个模型，无具体 Facade/View 定义。 |

同一布局下，Windows Clang Debug 共享构建的 CPU 回归通过 214/214。Windows Clang Debug 静态、
MSVC Release 共享和 Emscripten/Node 分别通过实例、容器与能力三组回归（各 3/3）。
