---
document_id: serialization-refactoring
title: Gneiss Serialization 重构设计 v0.06
version: '0.06'
status: draft
kind: refactoring
updated: '2026-11-28'
supersedes: '0.05'
dependencies:
- meta-refactoring
- core-refactoring
- project-development-guidelines
- memory
- container
related:
- serialization-core
- scene-prefab
- asset
legacy_filename: serialization-refactoring-design-v0.01.md
---


# Serialization — R05–R09 现行修订

R05-01/02：Native/Reflectable/Serializable/Editable 独立；Meta 注册或 Capability 存在不自动授权持久化。默认策略推导与显式契约（见后文 R07），指针、span/string_view、智能指针、runtime handle/type_id、Meta Handle 不默认持久化。Record policy explicit_only/all；field policy inherit/include/exclude + required。选中不支持字段报 schema error，不静默跳过；required 是存在性非 nullable。Meta 不内置持久化标志。

R05-03/04：独立 immutable plan_set 强持有 Registry，格式无关，eager reachable 从显式 record contract 和可选 root 构建；内部节点非拥有链接、递归占位，合法结构递归，representation-only 循环拒绝。直接格式读写不强制经过 Core Value。显式契约覆盖默认；策略先于能力检查，不猜优先级。无第二完整 Registry。R05-03 独立确认记录不完整，作为沿用方向。R06-06A 后从 meta::types(r) 筛显式契约，沿关联 descriptor 递归，不依赖完整类型索引；未注册 root 必须提供 type/typed 入口而非仅 ID（接口待定）。标准容器默认策略发现见后文 R07-11，不引入 Family/Intrinsic Metadata/强制 Extension Pack。

R05-05：Construct 新生命周期；Restore Into 保持根地址/生命周期，可能部分修改；Replace 候选后安装，仅无异常提交可强保证。普通值默认构造+恢复，特殊直接构造仅显式适配，失败目标未构造，外部副作用不回滚。Capture/Construct/Restore 独立资格；缺失非必需字段保留已有/默认构造状态；完整快照、部分数据、patch 区分。move-only setter 使用拥有 Any 安装。

R05-08：Optional None=Null，Some=内部值（默认要求非 Null，R07-07A）；Variant schema GUID + 稳定 alternative ID，非 index/类型 GUID；Owned Object 空 Null，非空 global actual Type GUID tag + 内容；候选校验由 Serialization 负责，Record GUID 与 tag 一致性仅在契约要求时验证。Reference 不遍历目标，领域身份协议见 R07-10。

R06-07A：Record 与 Property Path 统一稳定名称；逻辑名称变更迁移字段、Patch、Prefab Override 等持久化路径。二进制可用格式局部字段表/布局，不引入稳定整数 property_id。R06-09：Plan 与 Registry 上下文严格匹配，应用可一起发布新快照。Meta Freeze 与 Schema Compile 独立。

附录保留旧设计；冲突处以本节为准。未验证实现、格式兼容或性能。

## R07/R08 现行持久化契约（已确认）

### 授权、策略与 Plan（R07-11/12）

显式选择根/Record/Field 才授权持久化；选中后递归推导策略，不要求每个标准容器实例登记。Record 默认 explicit_only，all 仍需显式选择；required 是存在性，非 nullable。显式契约（含禁止）优先，不回退；无显式契约时收集默认候选，唯一候选策略才选择，再独立验证操作，零候选或歧义报 schema error。不可仅凭 Capability 存在或 owning 推断完整值；结构协议要求 complete coverage，拥有逻辑元素及所需访问/构造/安装能力，自定义默认保守 partial。无 Native Type Family/Intrinsic Metadata/自动关联注册。Plan 独立强持 Registry，格式无关，递归关联 descriptor，合法结构递归占位，representation-only 循环拒绝。显式策略也必须验证能力，不因执行失败切换策略。不统一要求原生移动或默认构造；按 Capture/Restore/Construct/Replace 及子节点实际路径验证。默认 Construct 需要可默认构造，特殊 Codec 显式。C array 等固定存储按原地访问与安装能力分别验证。

| 策略 | Core Value 逻辑表示 | 默认条件 |
|---|---|---|
| Scalar | canonical kind | 合法读写及拥有值约束；string_view 不默认 |
| GUID | GUID | 精确原生类型 |
| Enumeration | String | 已登记 canonical name，读别名，未知值报错；数值/Flags 显式 |
| Record | Record | 显式 policy、稳定 Type GUID 与名称 |
| Sequence | Sequence | owning、complete、合法元素；固定长度验证 |
| Identified Sequence | identified Sequence | GUID 非 nil 唯一，身份感知插入 |
| Map | Map | owning、complete、无歧义 Key |
| Set | Map Key + Null | 同 Map Key 约束，复用成员 Patch |
| Optional | Null 或内部值 | 内部契约不能产生 Null |
| Variant | Tagged | 显式 schema GUID + stable alternative ID |
| Owned Object | Null 或 Tagged | 显式候选、实际 Type GUID、合法派生契约 |
| Identity Reference | GUID | nil 为空引用，不编码为 Null |
| Representation | R 的表示 | 显式选择 |
| Custom | 自定义 | 显式选择 |

Map/Set Key 的持久化转换必须保持原生 comparator/KeyEqual 等价关系且无冲突；Core Key 限 bool/int64/uint64/string/guid，其他 Key 需显式无歧义表示或 Codec。Set Map value 必须 Null；确定性编码按逻辑 Key 排序，不依赖 unordered 遍历。Enum canonical 首登记名，别名读入，逻辑名修改须迁移。Variant runtime index 不持久化，重复类型仍按稳定分支身份；valueless 拒绝捕获。Optional Some 不再使用 Tag，嵌套 Optional/nullable Owner/未知 Null 能力的自定义契约默认拒绝；显式 Codec 可支持。Null 能力的 Plan 表达待定，保守拒绝未知。JSON/Binary 物理编码未锁定。

### 构造、恢复与安装（R07-05B/06A/08/09/12A、R08-01/02A）

Construct 创建新生命周期，普通值默认构造+Restore；Restore Into 保持根地址与生命周期，优先直接借用，允许部分修改；Replace 候选后安装，仅满足前置条件且具备强保证的安装才可承诺强保证（合法 noexcept 提交为充分路径之一）。Any 纯拥有，`make_any(type)`/`copy_any(any_ref)`/`make_any<T>`，不再有借用 Any。Sequence/Map insert、Optional/Variant emplace 使用 any&&；Value Ref set(const_any_ref) 直接复制或 set(any&&) 消费候选；成功清空，预检查失败保持，原生失败候选可能已改变。按值 Getter/Setter 通过 modify 候选递归写回，不提供事务。叶写入直接 set，不强制读旧值。普通容器不支持任意原地构造协议，不要求复制；无法通过所需原生操作路径恢复的对象由显式 Codec 或领域工厂处理。Owned Object 候选 Owner 直接默认构造实际 Derived，Restore、验证、移动 Owner；Derived 无需移动/复制，候选不合法拒绝。Representation 返回拥有 Any，移除 decode_into；恢复用候选+赋值，不隐式转换或链式执行。直接格式读写仍不强制经过 Core Value。

Capture 优先 const_any_ref 借用，无法借用才 read() 拥有临时值；move-only 成员可借用捕获，不要求复制。Construct 保留新对象构造初始值；Restore Into 保留已有值；Replace 使用新候选构造初始值；Required 缺失始终失败；finalization 待领域设计。Native/Meta/Serialization 不自动激活业务对象。

### 引用（R07-10）

Identity Reference Domain 为 runtime type_id（不持久化），声明 target_type 来自契约，数据仅 GUID，nil 空。写入不要求目标存在/已加载；不递归目标，不加载、不保活、不保存 Runtime Handle。Plan 保留引用语义以扫描依赖和提供 domain/target_type/identity；不能扫描所有 GUID 当引用。Scene/Prefab/Asset 负责适用的重映射、解析和业务验证。跨 World 复合身份、动态跨领域引用不在首版范围。旧 reference_policy/resolver/snapshot 不作为新默认协议。

### 路径与持久化边界（R08-07）

Meta 路径改名 `meta::value_path`，Core Path 独立。Plan 映射 Property 名、固定 Index、稳定 Identity、合法 Key；identified index 转 GUID，Optional Step 透明移除，Variant index 转稳定 scoped tag，Owned Object native type_id 转 actual GUID global tag。分支不匹配失败；动态无身份 Sequence 默认整体边界，Representation/Scalar/Enum/Reference/Custom 默认整体，不猜测子路径。Capture Path 与 Target Path 分离，Native Edit Boundary 可能因 Setter 上移。None↔Some、分支切换整体替换。Set 复用 Map 成员操作，不新增 Patch Kind。持久化路径不保存进程 ID/驻留编号。

### 验收及待决

测试默认策略歧义、显式禁止、partial/borrowed 拒绝、递归 Plan、Null 歧义、Enum 别名/未知值、Set 重复/非 Null、Key 等价冲突、Variant valueless、Owner 候选失败、引用扫描/重映射、直接 Restore 与 Setter 写回失败。格式、诊断、深度限制、Plan 资格精确约束、Schema 迁移和性能未验证；R09 已审查，实施待验证。

## R08M 内存与容器集成（现行补充）

Plan Set、索引使用长期普通 Tagged Resource；同步操作临时解析可使用 Scratch/Arena，返回 Core Value 及长期数据不得依赖其存储。临时 Any 遵循 Meta 自身策略；不引入仅为 allocator 传播的 Serialization Context。Resource 指针、Tag、capacity、bucket count 不持久化。Restore Into 保留目标标准容器 Resource；新对象遵循原生构造；不保证任意业务对象内部 Resource 保留或深层迁移。Candidate Move Install 可能分配或抛异常，swap 必须满足 allocator 等价前置条件，即使 noexcept。原有部分恢复、无通用回滚契约不变。

Core Record Key 与持久化路径拥有字符串；Plan Field 可使用 string_name。未知字段保留不触发 Intern；String Name 字段持久化为字符串，写入永久 Intern 需明确授权，不可信输入可限制已注册集合。具体授权实现待 R09 审查；不扩大默认持久化授权。参见 memory、container。未验证编译与异常测试。


## R09 执行与发布契约

Plan Set 持有 registry_ref；内部 Meta Handle 非拥有，Plan Handle 借用 Plan Set。策略选择先于可行性检查，不因失败回退。递归占位允许结构递归，Representation-only 循环拒绝；Nullability 未知保守拒绝透明 Optional。未知字段由 Core Value/Editor 权威数据保留，原生 Capture 不保证重建未知数据，不引入通用 sidecar。

Construct 失败销毁已构造对象并释放存储，不发布部分结果；自定义直接构造失败须留下未构造目标。Restore Into 保持根生命周期和地址，不保证子借用有效或整体回滚。Replace 候选构造失败不执行安装，最终保证依赖原生操作与运行时前置条件。Required 字段缺失报错；Patch 明确局部修改，不从缺失推断删除。Plan Build 完整发布或失败；外部副作用不回滚。

String Name 永久 Intern 写入须明确授权；具体授权接口、格式未知字段策略、Schema Migration、限制数值和 finalization 尚未锁定，不由实施者静默推断。



## 历史基线附录（仅供追溯，禁止作为实施契约）
# Gneiss Serialization 重构设计 v0.02

状态：阶段设计；R03–R05 尚未完成。原 serialization-core-design.md 完整保存在 archive，入口、Reader/Writer、诊断、Capture/Apply/Restore 等仍作为待复审基线，不宣称已完成重构。

## 1. 旧协议替换声明

旧文档 §6 中同一种引用按字段 reference_policy 决定内联/外部、空策略覆盖、默认内嵌、通用 reference_resolver 及 reference_snapshot 的旧签名，不再作为新默认实现依据。§2、4、5、7 中依赖上述语义的部分同样待重审。保留内容 codec 与专用适配的概念，不预先冻结新签名。

| 类型 | 新默认语义 |
|---|---|
| T / 容器 | 递归内联内容 |
| Optional | 可空内联 |
| Variant | 稳定分支 ID + 内容 |
| owned_object | 实际 Type GUID + 内联内容 |
| object_ref | 对象身份 |
| asset_ref | 资产身份 |
| 普通指针、引用、智能指针 | 默认不支持，递归限制 |

所有权树递归，身份引用不递归；不推断任意 C++ 指针所有权。不取消 Scene/Prefab 的身份重映射、延迟解析和目标类型验证；具体 Context 与解析协议待 R03–R05。普通格式不强制经过 DOM。

## 2. 拥有型多态恢复

读取 Type GUID，查 Registry 与显式 Base/Derived 构造关系，创建候选 Owner，恢复属性、验证，成功后 swap；不经过 Any，不回滚外部副作用。空态编码、信封具体字段、Core Value 中 Type GUID 的承载及恢复 finalization 待定。Variant 保留稳定分支 ID，不用运行时 index；Owner 不额外分配分支 ID。分支切换整体替换，当前分支成员可局部编辑，分支不匹配冲突。Variant 异常保证不强于原生容器。

## 3. D07/D08 技术基线（原章节编号）
### 10.7 Serialization 分派与 DOM

建议已确认的分派顺序：显式策略 > Representation > Scalar > Enumeration > Sequence/Associative/Optional/Variant/Reference > Object。并列结构能力有歧义时要求显式策略；选中后执行失败不回退。具体方向缺失操作的诊断、Reference 领域策略及 JSON/快照差异需在 Serialization 实现阶段细化。保持基线普通格式读写与快照入口分离，不强制 JSON 经过 DOM。

Capture/Apply/Restore 递归处理 Representation；写入 Value Ref 可 decode 后正式 set，或显式 modify 内 decode_into（遵守 D03）。默认无标签表示；需要脱离 Schema 保存语义时由 Serialization 类型策略提供可选 value_tag，不改变 Meta Contract。Core Value 第一版无 GUID/数学专用 Kind，结构身份仍使用 GUID。Binary 为共享不可变字节 Payload，按内容比较及 Hash；不允许作为 Map Key。暂不引入 cap::binary，不自动把 vector<uint8_t> 当 Binary；原生 Binary 映射协议待实际需求确定。JSON Binary 编码策略亦未决定。

### 11.6 持久化边界与路径映射（D08-02/03/15）

Serialization 实际选择的表达决定边界：Scalar/Enum/Reference/Representation 默认整体；Object 按属性；Associative 按键；稳定身份 Sequence 按 Identity；固定位置语义按 Index；动态无身份整体；自定义策略默认整体。固定位置由 Schema 明确，不按容器类型猜测。原生 Vector3.x 可编辑，但 Representation 默认记录整个 Vector3；不自动推导路径映射，不在 Representation Ops 增加映射。未来细粒度策略由 Serialization 扩展。

```cpp
struct persistent_path_resolution {
    meta::property_path capture_path;
    value_path target_path;
};
result<persistent_path_resolution> resolve_persistent_path(
    meta::const_instance root, const meta::property_path&,
    const serialization_context&);
```

沿实际序列化策略解析，Representation/动态无身份边界停止；Identified Sequence 将 Index 映射为 Identity；Optional/Variant 按持久化 Tag 映射；无法可靠映射则失败。原生 Key 与持久化 Key 的转换由 Serialization 策略负责，不由 Meta 隐式转换。Capture Path 与 Target Path 分离；Persistence Boundary 与 Native Edit Boundary 亦不同，后者可能需要宿主以执行 Setter。

上述历史分派中的 Reference 仅作为旧占位，新对象/资产引用与 Polymorphic 分派优先级尚待确定。持久化路径必须检查实际分支身份；不能把 Owner Type GUID 强行压入 uint32_t Alternative ID。

## 4. 后续验收
普通值直接读写、非法指针嵌套拒绝、候选恢复失败、类型不匹配、未知 GUID、分支冲突、引用不递归、Prefab 重映射。后两项依赖 R03–R05。

## R03-01/02 引用恢复（已确认方向）
Object Ref 直接恢复 GUID，不要求目标已加载，不需要普通指针 Fixup；World 按需解析。Runtime Handle 不持久化。Scene/Prefab 在实例化时负责适用的身份重映射，仍需加载完成后的业务验证与初始化。引用是整体持久化边界，不递归目标。具体编码、空值、Context、跨 Scene 实例与诊断待定。

## R03-03 资产引用（待确认）
候选纯身份 Asset Ref 可独立于 Asset Manager 恢复并收集依赖，运行时 Handle 由加载/绑定系统获取；快照不保活资源。现有 Asset 原文缺失，不改变其现行协议；统一 Reference Capability、SubAsset 身份及编码待评审。详见 meta-refactoring。

修订摘要：补充 R03-01/02 恢复语义，记录 R03-03 待确认边界。
