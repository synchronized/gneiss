<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 场景、预制体与实例替换

[目标设计](README.md) · [对象记录、引用与覆盖地址](scene-records.md) · [层级变换与姿态权威](transform-hierarchy.md) · [导入、身份与构建缓存](asset-pipeline.md)

按作者记录、覆盖合成、运行实例和替换提交四个阶段核对身份。比较离线构建与编辑器合成结果，检查失败后旧实例是否可用。

## 数据与模板

| ID | 已确认契约 |
|---|---|
| SPI01 | Authoring、Resolved、Cooked、Runtime 数据形态分离 |
| SPI02 | Resolved Graph 可以直接作为 Asset IR |
| SPI03 | Scene 与 Prefab 使用普通 AssetManager |
| SPI04 | AssetManager 不反向依赖 World |
| SPI05 | Scene 与 Prefab 共享 Object Graph Template |
| SPI06 | Scene 与 Prefab 不建立继承关系 |
| SPI07 | Asset Template 保存 Description 而非激活后的 Component |
| SPI08 | Authoring 使用结构化 Value |
| SPI09 | Runtime Template 优先使用不可变 Native Description |
| SPI10 | 不强制 Component Description 可复制 |
| SPI11 | 正式 Cooked Runtime 默认使用已展开模板 |
| SPI12 | Editor 与 Cooker 共享逻辑 Prefab Resolver |
| SPI13 | Cooked Template 可裁剪非必要编辑信息 |
| SPI14 | 已展开 Prefab 属于构建依赖，不自动成为 Runtime 加载依赖 |

## 身份与实例

| ID | 已确认契约 |
|---|---|
| SPI15 | Scene Instance 不拥有独立 EnTT Registry |
| SPI16 | 同一 Scene Asset 可以实例化多次 |
| SPI17 | Scene Instance Identity 与 Asset GUID 分离 |
| SPI18 | 持久化对象继续使用组合 Object Address |
| SPI19 | 临时 Entity 不强制具有 GUID |
| SPI20 | Prefab Instance 不强制创建额外 Entity |

## 准备与提交

| ID | 已确认契约 |
|---|---|
| SPI21 | Asset Ready、Prepared、Installed、Committed、Activated 分离 |
| SPI22 | Installed 候选不得被普通 System 观察 |
| SPI23 | 支持异步 Scene / Prefab 实例化便利接口 |
| SPI24 | 支持已准备 Prefab 的同步 Structural 实例化 |
| SPI25 | 异步实例化不依赖裸 World Facade 跨挂起存活 |
| SPI26 | 不可变实例化定义与单次 Prepared State 分离 |
| SPI27 | Prepared State 拥有实际准备结果 |
| SPI28 | Component Adapter 按需提供异步准备能力 |
| SPI29 | World 实例化策略与 Asset Dependency Policy 分离 |
| SPI30 | 不强制等待 Scene 中全部资产引用 |
| SPI31 | 所有必要异步准备发生在 Structural Transaction 之前 |
| SPI32 | 复用 World Request Endpoint 和 World Transaction |
| SPI33 | 不建立独立 Scene Transaction Framework |
| SPI34 | 先分配全部候选 Entity，再构造和解析引用 |
| SPI35 | 普通逻辑引用环允许存在 |
| SPI36 | 新建实例失败采用候选隔离及逆序清理 |
| SPI37 | 新建与已有实例更新的事务保证分离 |

## 生命周期与编辑

| ID | 已确认契约 |
|---|---|
| SPI38 | Additive Loading 与 Scene Replacement 显式区分 |
| SPI39 | Replacement 优先准备新场景后移除旧场景 |
| SPI40 | Scene Unload 遵循 Admission / Drain / Release |
| SPI41 | Scene Unload 不取消其他消费者的共享资产需求 |
| SPI42 | Scene 不强制等待独立领域资源的最终物理回收 |
| SPI43 | Prefab 实例不强制保活原始 Prefab Asset |
| SPI44 | Prefab Asset 热更新不隐式修改已有 Runtime Instance |
| SPI45 | Editor Authoring Document 为权威数据 |
| SPI46 | Preview World 是可重建的运行时投影 |
| SPI47 | 首版优先支持 Additive Scene，World Partition 延后 |
| SPI48 | 允许复用不可变实例化计划，不强制通用 Prefab Pool |

## 实施细化

Authoring Value → Resolver → Resolved Object Graph / IR → Compiler → Cooked Artifact → Loader → immutable native Description → World instantiation。Scene 领域定义 scene/prefab Payload 与 Loader Capability；AssetManager 只依赖擦除 Ops。Scene 多根，Prefab 首版单根；Variant 与 Definition 同一类型，Nested 为组合，展开依赖环禁止。作者地址、Scene Instance ID、EnTT Entity 分离；Hierarchy 环禁止，普通引用环允许。保留稳定 Component Instance GUID，首版同类型组件唯一。

候选 API（非已验证签名）：
```cpp
task<result<scene_instance>> load_scene_async(asset::ref<scene::scene_asset>, scene_load_options);
task<result<entity_id>> instantiate_async(asset::ref<scene::prefab_asset>, prefab_instantiate_options);
result<entity_id> instantiate(structural_context&, prepared_prefab&&, prefab_instantiate_options);
task<result<void>> unload_scene_async(scene_instance_id);
```
异步便利入口必须捕获安全 Endpoint/拥有型状态；返回的非拥有型 view 不延长 World 寿命。同步 prepared_prefab 必须满足本次安装条件，不仅是 Asset Snapshot；示例以右值表示移交本次准备结果的意图，具体签名待核验。右值引用本身不保证只消费一次。须区分入口拒绝时未转移的状态与已接纳后归执行者的状态。已消费的结果不得重新安装，重试按实际依赖重新准备。可共享的是不可变计划及其合法依赖。

## 实例化流程

异步阶段固定模板版本与 Reflection Generation，收集领域依赖、准备拥有型组件状态，不借用 ECS 跨 await。策略：Required Before Commit、Deferred Activation、Fallback Allowed、Reference Only，与 ADP 正交；允许合法占位，不等待全部引用。提交前重新验证 World、目标、父对象及版本资格。通过统一 Endpoint 提交拥有型请求；结构阶段同步分配全部 Entity、安装组件、解析引用、建立层级与 membership、验证、提交。候选仅在独占阶段可见；提交前失败时先清理未移交的局部状态，再按记录逆序清理。成功事件仅在提交后进入发布流程，按独立事件边界交付。必须成功的领域激活条件在提交前准备或验证，不能在提交后宣称自动回滚。既有组件更新遵守已确认的 CL13–24 / CUD（见 [Component Lifecycle](component-lifecycle.md)）；新建候选隔离不自动证明已有组件批次原子性，实际保证待验收。

## 卸载、替换及热更新

Additive 与 Replacement 显式区分；优先准备新场景后移除旧场景，需考虑双份峰值，不宣称跨领域全局原子替换。预算不足可拒绝，先卸载旧场景的破坏性切换必须由明确产品策略授权，不静默降级。Resolve、Prepare、Install、Commit、Activate 分离；先创建全部候选实体再解析内部引用；保留四种准备策略。提交后回调失败不自动撤销已提交实例，必要激活须作为提交前置条件。关闭 Scene admission，取消自身 scope/waiter，排空仍借用 Scene 的操作，安全点停用并移除实体，释放绑定及索引。共享资产 producer 不因单个 Scene 取消而取消；独立 GPU retirement 由领域服务保活。Scope 按需创建。模板只在实际借用、延迟实例化、Pool 或 Editor rebase 等需求下保活。Prefab 发布新版本不自动覆盖运行状态；Editor 以 Authoring 为权威，Preview 可重建，Play World 不自动写回。World Partition 延后，先验证 Additive Scene。

## 待验证

Caors 拥有型擦除及不可移动 Description、Adapter 精确签名、Prepared State 布局、结构阶段耗时、激活补偿、Replacement 失败保证。CL13–24 已确认，实施待验证。未源码审计、编译或性能测试。

## GSE01–24 已确认

- GSE01: Scene / Prefab 共享类型化 Object Graph
- GSE02: Component Record 使用 Caors Value
- GSE03: 组合 Object Address 与 Entity ID 分离
- GSE04: Resolver 归 Scene Resource，不依赖 World、EnTT 或 Scene Runtime
- GSE05: Resolver 不强制加载 Gameplay DLL
- GSE06: Editor 与 Cooker 共享 Resolver；Scene Compiler 归 Build Tools，Scene Runtime Integration 依赖 Scene Resource 与 World
- GSE07: Resolver 不隐式修改 Document
- GSE08: Override 表达持久编辑意图
- GSE09: Diff 不替代 Override Set；即使与 Base 相等也保留显式意图。类型化 Graph/Record 与 Value 属性共存。缺失对象、组件、属性、元素、Anchor 或领域冲突保留原 Override 和诊断，不按类型重定向；Resolver 不修改作者数据。关键冲突不得静默 Cook 成有效结果。GUID 重映射按身份/引用语义，Unsupported Scan 不等于无引用。
- GSE10: 不可变 Instantiation Plan 可复用
- GSE11: Prepared Instance 默认单次使用
- GSE12: 支持同步 Prepared 实例化及异步便利入口
- GSE13: Component Adapter 不重复 Meta
- GSE14: 普通组件优先通用 Adapter
- GSE15: Document 为作者数据权威
- GSE16: Editor 与 World Transaction 分离
- GSE17: Preview 失败不修改合法 Document
- GSE18: Undo 恢复作者数据而非运行时 Handle
- GSE19: Edit Session 验证 Revision
- GSE20: 独立 Play Process
- GSE21: 独立 Schema Export Process
- GSE22: 离线 Inspector 使用 Data/Editor Schema
- GSE23: 优先无 UI Editor Core 验收
- GSE24: Scene/Prefab/Editor Core 按新架构重建

首版单根 Prefab、多根 Scene；同类型普通组件唯一，内部集合使用稳定身份。Resolver 纯逻辑数据，展开环拒绝，普通引用环按 RG；冲突保留。实例化先分配候选实体再解析引用，结构提交隔离。必要激活在提交前完成准备与验证，在提交中保证无失败切换。可延迟激活及普通回调在提交后处理。Plan 固定依赖与 reflection generation；Prepared 不跨 await 借用 World。Editor 多文档事务、before/after 快照、Revision 冲突、Preview 重建、独立 Play 与 Schema Export 保持 SPI/EI/CUD 契约。PRC 一次性切换，不要求旧格式。具体 API 与目录为候选。当前可执行范围见[场景实例验收](../engineering/checklists/reconstruction.md)。

## GC-A01 / GC-A02（目标契约）

### 资产归属（GC-A01）

- 正式类型为 `gneiss::scene::scene_asset`、`gneiss::scene::prefab_asset`。具体资产由所属领域定义；`_asset` 表达明确资产语义，不机械应用于所有可管理类型。
- Scene 拥有 Payload 与 Loader Capability 实现；Asset Core 不依赖具体领域。依 ALR 注册并从 Reflection Generation 派生 Catalog，通用消费者使用 Catalog / Capability；不另建全部具体资产类型的底层模块。
- Composition Root 组织所选领域注册，Runtime 与 Build Tools 可有不同组合；注册入口名称不冻结。Namespace 不等于物理 Target。Scene Data / Resolver 不依赖 World，实例化由上层 Integration 组合；具体 Target 留 N9 核验。
- 共享 Object Graph Template、无继承、各数据阶段分离，沿用 SPI05/06/01；不冻结存储布局。
### 组件记录（GC-A02）

```cpp
namespace gneiss::scene {
struct component_record {
    caors::guid instance_id;
    caors::meta::stable_type_id type;
    caors::value data;
};
}
```
`caors::value` 遵循 CNP20 扁平命名（旧 data::value 为逻辑称呼）。持久字段为 instance_id/type/data；类型身份定义见 [Gneiss 接入](caors-integration.md). 普通组件同 Entity 同类型唯一；作者组件实例 GUID 与类型身份、运行时 incarnation 独立。持久记录不持有原生组件，原生 ECS 组件不强制保存作者 GUID。地址沿用 Object Address + Component Instance GUID；嵌套实例路径不可省略。
属性修改保留实例身份，删除后新建生成新 GUID，Undo 恢复原 GUID，Redo 恢复该次创建身份。保存/加载保持身份；Prefab 实例化保留来源身份而非运行时唯一身份。Override 指向已删除组件时保留冲突，不按类型自动重定向。复制与 Variant 遵循既有 Address Remap / 来源身份契约。映射所有权留 GC-A03。REF/OM/CUD/SPI 既有契约继续有效。
验收：同类型删除重建不误用 Override；Undo 恢复；多个 Prefab 实例独立；异步旧 incarnation 不可提交；持久记录 round-trip；Asset Core 不链接具体领域。

GC-A03：Scene Instance/Prefab 来源及身份映射由 Scene Runtime Integration 管理 per-World 状态，World Core 不硬编码领域类型；优先评估现有 Resource，存储与销毁顺序待核验。见 [World](world.md)。

## GC-A08 — 作者数据 Schema 演进（Accepted / Planned）

GC-A08.1–16 已确认。Format、Schema、Artifact、Importer、Protocol Version、Registry Generation、Asset Revision 分离；不补建旧 Gneiss/Granit 兼容链，保留有价值作者数据的一次性转换。通用 Schema Version/Fingerprint 与线性迁移权威见 [Gneiss 接入](caors-integration.md)。Stable Type ID 不随 Schema 演进改变。Document 级 Manifest 保存每个类型的版本及 Fingerprint，同一文档同一类型仅一个版本；scene::component_record 保持 instance_id/type/data。Prefab 依赖各自保留版本，Resolver 合成前验证并规范化；剪贴板、跨文档复制及独立导出携带 Schema 上下文。Gneiss 负责引用、Override、Path 重映射与领域事务；Data 与 Path 分离迁移，字段拆分等操作转换由领域处理，整文档候选验证后发布；Editor 显式提交迁移候选，失败保留原数据，未知数据不得静默丢弃，缺失迁移时受限编辑或只读。Cooker 可内存迁移但不默认覆盖源文件；Runtime 消费兼容 Cooked Artifact，不默认执行历史作者数据迁移。作者数据优先迁移，派生数据优先重建。Fingerprint 算法、Manifest 编码与具体 API 待核验。

## 嵌套实例与场景切换

本节将 [REF、ADDR 与 PO](scene-records.md)、SPI、GSE、CUD 放在同一示例中核对。示例中的字母代表不同稳定身份，路径只用于说明解析，磁盘格式与物理索引布局留实施核验。

### 一个场景，两道门，四盏灯

Scene 有普通对象 C 和两个门实例 X、Y。两者使用同一个 Gate Variant。它继承 Gate 的根 R 及两个 Light 实例 Z、W。每个 Light 含根 M 和子对象 N。Variant 只修改属性，不增加地址层级。把同一 Scene 加载两次，得到运行时实例 A、B。

| 查找意图 | 规范结果 | 需要保留的依据 |
|---|---|---|
| X 内 Z 的 M 引用同一 Light 中的 N | `[X,Z]/N` | Light 的局部声明以该次嵌套路径为基准。 |
| Gate 文档声明引用 Z 的根，应用到 Y | `[Y,Z]/M` | Document 从 Gate 文档根解析，再放进 Y。不得直接从最外层 Scene 查找。 |
| Scene 显式覆盖 X 中某个字段，使它指向 C | `[]/C` | 引用值声明在 Scene，目标字段所在的内部路径不能替代声明来源。 |
| 同一组件出现在两盏灯中 | `[X,Z]/M` 和 `[Y,Z]/M` 各加原组件实例 GUID | 类型相同不合并。删除再新建同类型组件也不自动继承旧 Override。 |
| 卸载 A，保留 B | B 的地址映射保持有效 | 旧 A 的运行时身份失效，未完成的 A 请求不能改写 B 或重载后的新实例。 |

一次展开为 1 + 2 × (1 + 2 × 2) = 11 个对象。两次加载得到 22 个运行时对象。用完整 Scene Instance 与规范地址作为逻辑键，可在同一 World 中区分全部对象。Cooked 可将其编译为实例局部索引，不能共享同一份可变 Entity 映射。运行时动态创建的临时对象仍可没有持久地址。

### 合成、覆盖与重导入

1. 固定本次处理的输入版本，逐文档核对 Schema，再迁移数据、路径与操作。保留值的声明上下文和稳定身份。未知作者数据保留原内容，无法安全解释的操作给出诊断。
2. 对 Variant 的 Base 和 Nested 的 Source 沿当前展开链检测回边。兄弟重复使用同一个 Prefab 合法。缓存不可变结果时，每个放置点仍须独立绑定实例路径，不能把第一次展开的地址写回共享模板。无环但展开规模过大时，按实际预算停止并指出来源链。
3. 先得到来源层的合成结果，再按当前层持久顺序应用 Override。外层操作能访问已展开的内层目标。依赖新增实例的操作先验证来源。不能把所有层的操作按种类重新排序。展开依赖环、Parent 环与普通对象互引分别判定。
4. 例如重导入删除组件 K，并在相同对象上新增同类型 K2。对 K 的属性覆盖保留原 ID 和冲突，不能移到 K2。若新增元素与 Base 撞 ID，依赖此次新增的写入标记为 dependency_failed，不能落到 Base 元素。独立覆盖继续计算。Editor 可展示部分结果，正式 Cook 默认拒绝未解决冲突。
5. 即使显式覆盖已等于新 Base 值，也保留该操作；Revert 后才重新继承。向来源层 Apply 时重新核对引用作用域。上表示例中的 C 只存在于 Scene，不能直接写回通用 Gate。无法合法映射时拒绝本次跨文档修改，相关作者文档保持不变。

复制 X 为另一个实例时，分配新外层身份，内部 Z、W、M、N 保持来源身份。随副本移动的内部引用重映射，显式指向 C 的外部引用仍指向 C。普通 Reparent 只改层级。Unpack 或 Extract 改变身份作用域时，先在候选中验证地址映射、引用、锚点与覆盖目标，再一起发布。扫描能力不足时不能推断没有引用。

### 从模板到可见实例

| 时点 | 允许的工作 | 失败处理 |
|---|---|---|
| 异步准备 | 固定模板、反射代和实际依赖。必要资源先准备，允许延后的依赖按声明策略处理。 | 终结本次请求，释放自己的候选及等待资格，不取消其他消费者的需求。 |
| 进入结构窗口 | 核对 World、目标实例、父对象、请求版本和接纳状态。按选定版本策略验证，不能把固定版本一律当作过期。 | 失去资格即停止安装。已接纳请求仍须终结，旧结果不得清除新请求。 |
| 构造与解析 | 先分配全部候选 Entity 与本次映射，再安装组件，解析前向与双向引用，建立 Parent、Sibling Order 和 Membership。 | 缺必要目标、重复身份、层级成环或约束不满足时清理候选。未解析的作者引用保持原身份。 |
| 最终验证与提交 | 复核资格和跨对象不变量，预留索引、清理记录及必要领域资源，按承诺完成无失败切换。 | 无法证明必要激活可安全切换时在提交前拒绝。若承诺意外破坏，报告实际提交事实及故障。 |
| 提交后 | 发布合法结果，按约定交付通知并推进可延迟激活。 | 区分已提交与尚未可用的功能。按领域策略降级、诊断或进入故障，不把已提交结果改为未安装。 |

结构阶段不可跨 await。异步依赖尚未准备好时在独占阶段外继续准备。Web 应单独测量最大同步安装与解析时间；后台解码不能证明提交不会卡顿。若超出产品预算，先定位不可分割的操作，不能通过跨帧暴露半安装对象来缩短单次调用。

### 替换失败后哪个场景仍有效

默认路径先准备新场景，再移除旧场景。以下按同一次替换请求说明，假设没有独立的用户卸载或 World 关闭。Additive 加载不触发旧场景移除。

| 故障点 | 对旧场景的影响 | 应记录的结果 |
|---|---|---|
| 新模板缺失、准备失败、峰值预算不足 | 旧场景继续运行 | 未提交。不得自动改为先卸载旧场景。 |
| 新候选安装或提交前验证失败 | 清理新候选，保留旧场景及其索引 | 无新场景成功通知，无泄漏的候选 ID。 |
| 新场景已提交，旧场景尚未移除 | 按实际接纳与可见状态分别跟踪两者 | 记录新实例身份、旧实例状态及切换进度。不能仅凭新实例存在就宣布替换完成。 |
| 旧场景已停接纳，仍有在途访问 | 持续排空实际借用，保留清理依赖 | 不自动恢复旧业务，不重复安装新场景。 |
| 旧实例已移除，外部资源仍在退休 | 旧 ID 无效，独立领域持有实际资源 | 单独记录逻辑卸载与实际回收。延迟激活失败不会复活旧实例。 |

峰值示例：同一预算池容量 100 MiB，已占用 68 MiB，其中含旧场景 28 MiB。新场景新增独占资源 26 MiB，安装时还需 12 MiB 临时空间。若三者同时存活，峰值为 106 MiB。即使释放旧资源后的稳态只有 66 MiB，本次也不能按稳态准入。共享资源按实际新增占用计算，旧资源只有实际释放后才从账上扣除。

当前契约没有统一规定新旧场景是否允许共同参与一个模拟步，或何时切换活动相机和环境。实施前按产品选定可见性策略，验证切换窗口内的更新、输入、提取和故障处理。不得从结构提交成功推导出跨领域原子切换。

**待确认建议**　普通 Replacement 优先在同一 World 的安全边界切换活动场景。提交前由旧场景接收正常更新。切换时一并更新该场景负责的输入、活动相机与环境选择，下一次正常更新只把新场景作为此次替换的活动方。旧实例可继续清理，显式 Additive 场景不受影响。过渡期双场景模拟需明确业务策略。此建议不改变已确认的多阶段替换保证。

## 替换与渲染提取

延续上述待确认建议。渲染侧只读取业务已提交的可见集合。对象、玩法相机和环境必须形成相容输入。不要用新相机能否绘制来决定 World 的结构事务是否成功。若旧场景的可见数据已被快照独立持有，旧 ECS 实体可按其自身条件清理；若仍有提取任务借用，先排空相应访问。逻辑卸载不等于 GPU 资源已经回收。见[场景同步、视图与资源释放](rendering.md)。
