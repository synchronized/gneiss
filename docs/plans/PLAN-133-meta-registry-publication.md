<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->
# PLAN-133：Meta 注册表的构建、发布与显式上下文

## 状态与目标

实施中。以 [Registry 草案](../design/meta-registry-design.md) 为设计输入，[ADR-134](../decisions/ADR-134-meta-registry-publication.md) 记录所有权决策。以引擎启动、资产工具、编辑器和序列化均能从各自宿主取得冻结表为完成条件。

基线中，`create_registry()` 返回共享可写句柄，`freeze(r)` 就地冻结，`resolve<T>()`、`view(x)` 和默认序列化上下文能取得进程默认表。对象与枚举分开存储，冻结时复制继承字段，遍历只包含对象。现有能力查询和属性访问协议继续使用。`property_ops.state` 已删除。

## 四项实施约定

1. 无上下文的 `resolve<T>()` 和 `view(x)` 提供原生语义。凡需注册字段、扩展或多态身份的调用，由所有者显式传入同一冻结表。先迁移消费者再切换短写语义，用实际字段读写与 JSON 往返发现静默丢字段。
2. 分开发现和验证。正式类型、显式登记的 native 和直接声明字段的 native 可按身份发现。容器、variant 等间接关联仍递归校验对象叶类型，沿用显式 representation 的既有例外。校验过程不把间接叶子加入索引。
3. 保留 GUID-only 动态描述及属性绑定。低层入口接受 `type_definition` 和与声明顺序一致的 `property_ops`；成功后可在原表按 GUID 找到声明并访问字段。原生类型可重新关联上下文；纯动态描述只认原表。用两张表注册相同 GUID 验证隔离。
4. type、enum、capability 子 builder 只在 commit 成功时消费。失败保留定义，可补齐依赖后用同一子 builder 重试；重复字段或冲突配置可丢弃后重建。子 builder 弱关联构建环境，宿主移动后仍可提交，宿主被替换、销毁或发布后返回 invalid_state。字段配置代理借用其 type builder 对象，其父对象移动或销毁后代理失效。

## 实施顺序与退出条件

| 阶段 | 实现范围 | 阶段验收 |
|---|---|---|
| A 构建入口 | registry_builder 唯一持有新建表的写权限，支持 contains、移动和消费式 freeze；接入类型、枚举、扩展和低层定义 | 未提交子 builder 不阻塞发布；缺少目标的扩展可重试；缺少依赖的表可补注册后发布；发布的句柄可完成属性访问及 JSON 往返 |
| B 身份和记录 | 将枚举并入正式记录集合，建立 native ID 和 GUID 双索引；显式 native 登记幂等，正式登记允许升级，后续 native 登记保留已有 record | 冲突或分配失败时所有索引一致；nil GUID 不可查；仅 native 不出现在正式类型遍历 |
| C 冻结与继承 | 每个声明字段仅存一份；先按基类顺序准备有效字段指针、名称索引和直接字段类型索引，再以 noexcept swap 发布 | 缺基类、环、重名、重复 ID、叶类型错误和分配异常均不发布部分结果；多层继承通过名称及 ID 均访问正确的原始字段和对象地址 |
| D 查询与遍历 | 实现显式重新关联；关联类型继承表；range、iterator、元素均保活元数据；遍历包含枚举，顺序无保证 | 空表与未注册原生类型可用；跨表绑定拒绝；临时范围产生的 iterator 可安全使用；C++20 forward_range 检查通过 |
| E 迁移真实所有者 | 先迁移独立资产 loader，再迁移引擎初始化、序列化、场景、Runtime、Editor 及测试夹具；逐个检查无参查询、默认构造上下文和模块注册回调 | 独立宿主同时使用不同字段或 capability 设置；引擎启动和编辑器属性读写均取得正确注册表；删除全局表、旧注册与原地冻结入口，将 registry_ref 收紧为共享 const 句柄 |
| F 并发与收尾 | 清除查询锁前核查冻结数据、扩展及查询缓存；更新当前接口说明 | 独立构建和并行只读覆盖；检查元数据析构、范围保活；按可用平台执行 sanitizer 和消费端回归，记录未执行项 |

阶段 A 使用现有存储和冻结算法，旧入口在消费者迁移期间保留。不能据此宣称全部查询只读、默认表已退出或冻结异常安全已经全面验证。迁移以同一条调用链上的生产者和消费者为单位。

## 阶段 A 实施结果

已接入类型、枚举、能力扩展及低层 GUID 定义。以下是独立资产宿主实际使用的发布流程，省略命名空间限定。

```cpp
result<meta::registry_ref> create_builtin_loader_registry() {
  meta::registry_builder builder;
  auto status = serialization::register_builtin_types(builder);
  if (status.failed())
    return status;
  status = register_builtin_loaders(builder);
  if (status.failed())
    return status;
  return builder.freeze();
}
```

发布后的表供资产构建和运行期加载使用。材质解码从加载类型取得同一上下文。独立宿主失败时可以丢弃整个 builder；一组模块调用中较早的成功登记仍保留，重试粒度是失败的子提交。

Windows Clang Debug 已验证子 builder 随宿主移动、销毁、替换及发布时的行为；类型、枚举、扩展提交失败后重试；冻结遇到缺少叶类型或能力回调抛异常后重试；发布后字段遍历与 JSON 往返。资产集成测试覆盖正式材质、纹理依赖及无效粗糙度的字段诊断。

## 阶段 B 实施结果

对象和枚举已共用正式记录集合。运行时 ID 和非空 GUID 各有一个索引。可用 `registration::native_type<T>(builder)` 把原生类型加入索引；`builder.contains<T>()` 仍只表示正式登记。原生登记可重复，后续正式登记会升级同一项。不同运行时类型争用同一 GUID 返回 invalid_argument。

直接字段的原生类型现已在冻结准备期间收集，运行时按键查询无需调用容器的元素回调。叶类型依赖仍单独递归校验。原生身份使用 `type_identity<T>::guid()`，字段的持久化标量继续采用原有存储类型；窄整数和枚举可以共用编码，同时保有各自的查询身份。序列化内置登记显式加入基础标量。

Windows 共享调试 CRT 的故障注入覆盖仅原生登记及正式登记的分配路径。每次失败后可用另一运行时类型占用同一 GUID，随后发布并检查旧 ID 不可见、正式记录数正确。Windows Clang Debug 全量构建通过，218 项 CPU 测试全部通过。下一阶段仍需把继承字段副本替换为指向原始声明的索引，并对冻结过程独立验证异常安全。

## 验证与非目标

- Meta 层覆盖 builder、GUID-only、索引、继承地址调整、字段范围、跨上下文绑定和失败重试。
- 序列化层使用有字段的对象，校验 JSON 内容和反序列化后的值。消费端覆盖独立 loader、场景和编辑器，断言实际可见字段及模块绑定。
- 发布前检查旧 API 的剩余调用以及原生短写是否意外用于读取注册信息。共享库边界保持下游可链接；业务对象寿命独立于元数据句柄。
- 本计划不引入热重载、注销、overlay、模块 token 或脚本对象存储。跨库身份兼容细节与索引性能沿用草案的 D10、D13 议题，变更前分别补身份用例与基准。
