<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 导入、身份与构建缓存

[目标设计](README.md) · [逻辑产物与物理包](artifact-format.md) · [资产需求、版本发布与关闭](asset-manager.md) · [场景、预制体与实例替换](scene-prefab.md)

用子资产重排、导入中断和缓存命中检验身份稳定性。只有完整且通过验证的一组输出才能对下一次构建可见。

## 导入流水线

- IP01 类型化 Pipeline DAG：多输入、多输出、分支；首版受控 C++ Builder，不要求可视化图编辑器。
- IP02 领域 IR 独立于源格式；glTF/FBX/OBJ 可共享 Mesh IR，复用已有适用领域类型，不创建巨大通用 IR。源坐标规范化与目标平台处理分离。
- IP03 IR 不强制 Data Value；几何、图像、动画采用类型化连续 Buffer，逻辑设置、描述及作者属性使用 Data Value/Schema。
- IP04 Stage 普通 C++ 类型，模板 Model/Ops 擦除；不要求基类或 Meta Capability，执行定义归独立 Stage Registry。
- IP05 Importer/Processor/Writer Registry 共享执行基础，分别按源格式、IR/配置、Asset Type/Artifact Format/Target Profile 选择；单一事实来源，歧义拒绝，不依赖注册顺序。
- IP06 显式类型化端口；构建时验证类型、必需端口、依赖和环，不以全局 Context 字典隐式传递 IR。
- IP07 受控 Extension Point 与类型化 Fragment；扩展可提供子图，明确输入输出及依赖；冲突或歧义拒绝，不允许任意按名称插入。
- IP08 Read/Consume：默认不可变输入；只有无其他消费者、缓存或共享 Owner 需要原数据时才转移所有权并复用存储，否则复制或重新分配。
- IP09 Pipeline 负责异步编排、取消、预算和依赖；Stage 同步或异步入口，CPU 并行使用 Caors Jobs，不在 Worker 阻塞等待 IO 或无约束等待子 Job。
- IP10 Stage Settings 独立 Schema；Stage Type GUID、Stage Instance GUID、Settings Schema GUID/version 分离；复用 Schema-first Editor，算法版本独立于设置 Schema。
- IP11 显式 Target Profile（平台、图形能力、质量、features），跨平台 Cook 不隐式读取宿主作为目标；纳入相关缓存指纹。
- IP12 Stage Cache 使用完整实际输入指纹：Stage ID/version、设置、相关目标配置、输入与工具链；仅缓存可追踪、可验证且副作用契约明确的 Stage。首版完整 Import Result Cache，逐 Stage Cache 按需。
- IP13 外部输入通过受控 Source Reader/Dependency Recorder 或显式声明追踪；无法追踪则限制缓存。Context 仅提供目标、源读取、依赖、预算、诊断、进度、执行和取消设施。
- IP14 固定输入/设置/目标，执行 DAG，验证候选 Artifact Set，检查发布资格后提交 Manifest；必需失败停止依赖后继，已启动工作排空或合作取消；取消、过期或写入失败不发布，保留旧结果，孤立不可变产物可 GC。
- IP15 Editor 与 Cooker 共享 Pipeline；Cooker 使用 Manifest-pinned Session、固定实际输入指纹并严格验证依赖闭包，不重复实现处理器。

候选 API（非已验证签名）：stage_descriptor{id, version, name, inputs, outputs, settings_schema, execution, cache}；stage_settings_record{stage_instance_id, settings_schema, content}；builder.add&lt;Processor&gt;(typed_output_ports...)；process(const Input&, const Settings&, import_context&) -> result&lt;Output&gt;，或 process_async -> task<result&lt;Output&gt;>。Fragment 例如 after_optimization 输入 Optimized Mesh，输出 Meshlet Data，Writer 显式消费两者。Stage Registry 不重复存储 Meta 类型定义；Settings Schema 仍由 Reflection Generation 导出。

## 子资产身份

- SI01 Source GUID 与 Asset GUID 分离；源可生成零至多个资产；Source Object Key、Artifact Hash、Runtime Revision 均不是 Asset GUID。
- SI02 默认持久 GUID 映射；确定性派生仅在可靠稳定 Key 下作为优化，不替代身份记录和冲突处理。
- SI03 权威 Source Metadata（建议源文件关联 .meta Sidecar）包含 Source GUID、子资产映射、设置、迁移、Tombstone，纳入版本控制；Import Database/Cache、Artifact Store 为可重建派生数据，删除缓存不破坏身份。
- SI04 Importer 提供带命名空间的 Source Object Key 与身份依据，声明稳定性；glTF 数组索引及不保证跨导出的内部 ID 仅为定位证据。
- SI05 保守一对一匹配：显式映射→可靠持久源 ID→Importer 保证稳定的 Key→辅助证据；名称、路径、内容、拓扑、下标不能单独证明身份。歧义诊断，不静默复用；保留旧发布结果。
- SI06 删除保留 Tombstone，GUID 不分配给其他资产；可靠原身份或显式恢复才恢复旧 GUID。持久 Ref 保留，Registry 报 Removed/Missing；既有 Snapshot 正常保活，Handle 为 Removed 且不能取得 Current Snapshot；开发期仅由领域 Binding 显式保留旧内容并标明状态。Tombstone 不要求保留 Artifact。
- SI07 Split/Merge 显式选择身份继承，一对一；身份迁移与项目引用重写分离，不自动猜测或默认永久 GUID Alias。
- SI08 独立可引用 Generated Asset 使用 Asset GUID；内部 LOD/Mip/Meshlet 等使用所属 Artifact 的内部 Key/Chunk ID。
  后续[虚拟纹理](asset-streaming.md#虚拟纹理扩展边界)的切页与边界扩展设置参与构建指纹，调整这些设置不改变源纹理身份。
- SI09 Generated Asset 使用稳定 Producer Instance、来源资产及语义输出角色；不依赖 Stage 顺序、算法版本或内容 Hash；多输出必须可区分。
- SI10 Imported Prefab 同时保持 Asset GUID、Game Object GUID、Component Instance GUID；源对象 Key 映射对象身份，组件角色辅助映射组件身份；删除后新增同类型不能无条件继承。
- SI11 Importer 管理生成 Prefab，用户修改通过独立 Variant/Instance Override；重导入只更新生成资产，失效覆盖按既有 Rebase/Conflict 契约保留。
- SI12 Source Move/Rename 保留身份，Duplicate 新建 Source 与子资产身份并重映射副本内部引用；外部共享引用保留；Sidecar 复制冲突不按扫描顺序裁决。删除/恢复显式处理。
- SI13 统一 Import Identity Session：Discover→Reconcile→Process→Write→Validate→Commit；Importer/Processor 共享候选映射，动态生成资产可申请身份，不直接修改正式 Registry。
- SI14 Sidecar 权威，Manifest 派生且记录身份 Metadata Revision/Fingerprint；发布验证二者一致，崩溃后检测并恢复/重导入；不假定两个独立文件原子替换等于跨文件事务。
- SI15 Editor 提供身份冲突修复；Cooker/CI 默认拒绝未解决歧义，可消费已提交的显式迁移配置。

候选结构（非磁盘 ABI）：source_object_key{identity_domain,value}；sub_asset_record{id,type,source_key,display_name,evidence}；source_metadata{source_id,importer,sub_assets,tombstones}；generated_asset_key{producer_instance,source_asset,output_role}；generated_object_identity{source_key,object_id}；generated_component_identity{object_id,component_type,component_role,component_id}；identity_transfer{previous_asset,new_target}；import_identity_session.resolve(key,type)/resolve_generated(key,type) -> result&lt;guid&gt;。Sidecar 保存 metadata_version、设置 Schema 版本及映射；具体编码、证据协议、匹配规则、并发提交和恢复顺序待实现验证。

## 流水线契约

| ID | 契约 |
|---|---|
| APC01 | Import Pipeline 与 Compile Pipeline 逻辑分离 |
| APC02 | 不强制 Asset IR 持久化到磁盘 |
| APC03 | Source Document 与 Asset IR 分离 |
| APC04 | Source Document 使用局部对象身份 |
| APC05 | Asset IR 使用正式资产身份及引用 |
| APC06 | 支持 Simple Importer 路径 |
| APC07 | 支持 Translator + Processor + Emitter 路径 |
| APC08 | 不同 Source Format 可以共享领域 Document 和 Processor |
| APC09 | Stage 使用普通 C++ 类型及模板 Model |
| APC10 | 不建立通用 Pipeline Stage 基类 |
| APC11 | Pipeline 使用显式类型化输入输出 Port |
| APC12 | Pipeline Definition 使用 DAG |
| APC13 | Pipeline Definition、Resolved Plan、Run 分离 |
| APC14 | Resolved Plan 不保存单次执行 IR |
| APC15 | 可变 IR Storage 归单次 Pipeline Run |
| APC16 | Pipeline DAG 不等同于 Caors CPU Job Graph |
| APC17 | 复用 Caors Async 和 Jobs 执行设施 |
| APC18 | IR 默认采用不可变读取 |
| APC19 | 只有满足独占条件时才允许 Consume |
| APC20 | 无法证明独占时禁止破坏共享输入 |
| APC21 | 扩展通过显式 Extension Point 和 Fragment |
| APC22 | 新增插件不自动改变已有 Pipeline |
| APC23 | Fragment 选择及组合顺序必须明确 |
| APC24 | Stage Registry 独立于 Meta Type Registry |
| APC25 | Stage Registry 初始化后冻结 |
| APC26 | Stage Settings 复用 Meta Schema |
| APC27 | Import 与 Compile 共享 Pipeline 执行基础 |
| APC28 | Compiler 不负责分配新的逻辑资产身份 |
| APC29 | 简单资产允许默认 Reflected Compiler |
| APC30 | 不强制每种资产拥有独立 IR 类型 |
| APC31 | Import Settings、Compile Settings、Target Profile 分离 |
| APC32 | 首版采用受控 C++ Pipeline Builder |
| APC33 | 首版不实现通用可视化 Pipeline Editor |

## 领域边界

Import: Source → Document → Asset IR Set；Compile: IR + Settings + Target Profile → Cooked Artifact；Runtime Loader: Artifact → CPU Asset。简单 Importer 可直接产生 IR，默认反射 Compiler 仍遵守 Artifact 契约。IR 可仅在内存中存在。Document 使用局部 ID，Emitter 经 Identity Session 获得正式 GUID；Compiler 不分配逻辑资产身份。几何、图像、动画采用类型化连续 Buffer，不强制 Data Value。

## 阶段与执行图

Stage 普通 C++ 类型，模板 Model/Ops 擦除；同步或异步入口，显式类型化 Port。独立 Stage Registry 初始化后冻结；Settings Schema 复用 Meta，Stage Type/Instance/Schema ID 与算法版本分离。Build Environment 保活 Registry、Reflection Generation、代码及服务。Definition 描述图；Resolved Plan 展开显式 Fragment、绑定 Settings、验证类型/必需输入/环；Run 拥有实际 IR、Source Snapshot、依赖记录、Identity Session、诊断及取消状态。Plan 可共享但不捕获 Run 数据。

候选 API（非已验证签名）：
```cpp
pipeline_builder builder;
auto source = builder.input<source_snapshot>();
auto model = builder.add<gltf_translator>(source);
auto meshes = builder.add<extract_meshes>(model);
auto optimized = builder.add<optimize_meshes>(meshes);
auto collision = builder.add<build_collision>(meshes);
auto result = builder.add<model_emitter>(model, optimized, collision);
auto pipeline = builder.build(result);
```
Port 是构建期图局部身份，不是实际数据。Pipeline 负责异步编排；CPU 区段复用 Caors Jobs，不阻塞 Worker 等待 IO/子 Job。

## 所有权与扩展

Read 默认不可变；Consume 仅在无其他待执行或运行中消费者、缓存或外部共享拥有者且具消费权限时允许转移存储；不能仅依赖 use_count。否则复制或重新构建。首版不做通用 COW。Extension Point 定义输入输出契约；Fragment 可为子图，显式选择，Replace/显式 Chain 优先，Branch 可由 C++ Builder 表达。歧义拒绝，不依赖插件注册顺序。

## 设置与范围

Import Settings 解释源；Compile Settings 决定构建行为；Target Profile 显式描述目标能力，不从宿主隐式推导。首版完整 Import Result Cache，逐 Stage Cache、可视化编辑、通用脚本、分布式构建延后。先 PNG → IR → Compiler → Loose Artifact → Loader → GPU Builder，再 glTF 多资产 DAG。IP12–IP15 的实际输入指纹、依赖追踪、候选验证、取消排空和 Editor/Cooker 共享继续有效。

## 验证

待验证 Port 类型系统、擦除存储、Stage Registry 所有权、Caors API、并发 Read/Consume、Fragment 冲突及缓存指纹。未源码审计、编译或性能测试。SI01–SI15 继续有效，由下文 SIT 契约细化。

## 子资产身份与事务

| ID | 契约 |
|---|---|
| SIT01 | Source GUID 与 Asset GUID 分离 |
| SIT02 | Source 可以生成零至多个平等资产 |
| SIT03 | Main Asset 仅作为 Editor 展示入口 |
| SIT04 | Source Object Key 不等于 Asset GUID |
| SIT05 | 区分 Persistent ID、Stable Key 和 Locator |
| SIT06 | 持久化身份映射作为权威记录 |
| SIT07 | 内容 Hash 不替代资产身份 |
| SIT08 | Sidecar 纳入版本控制 |
| SIT09 | Import Database 和 Artifact Store 可重建 |
| SIT10 | 身份匹配采用保守的一对一规则 |
| SIT11 | 辅助证据不能单独证明资产身份 |
| SIT12 | 身份歧义不得静默复用 GUID |
| SIT13 | Import Identity Session 归单次 Pipeline Run |
| SIT14 | Stage 不直接修改正式 Asset Registry |
| SIT15 | 支持 Declare 与 Emit 分离 |
| SIT16 | Generated Asset 使用稳定 Producer Instance 和 Output Role |
| SIT17 | Stage 算法版本不直接决定资产身份 |
| SIT18 | Artifact 内部 Chunk 不分配独立 Asset GUID |
| SIT19 | 删除资产保留 Tombstone |
| SIT20 | Tombstone 恢复需要可靠身份依据或显式操作 |
| SIT21 | Split / Merge 采用显式一对一身份继承 |
| SIT22 | 身份继承与项目引用重写分离 |
| SIT23 | 首版不建立永久 GUID Alias |
| SIT24 | Imported Prefab 保持 Asset、Object、Component 三层身份 |
| SIT25 | 用户修改通过 Variant / Instance Override 保存 |
| SIT26 | Source Move / Rename 保持身份 |
| SIT27 | Duplicate 分配新身份并重映射内部引用 |
| SIT28 | 重复 Sidecar 身份冲突不得按扫描顺序裁决 |
| SIT29 | Import 以 Source 候选资产集合为主要提交边界 |
| SIT30 | Import 与目标平台 Compile 可以独立提交 |
| SIT31 | Import 提交前验证完整候选及输入版本 |
| SIT32 | 过期 Import 不得覆盖当前结果 |
| SIT33 | 不同 Source 允许并行 Import |
| SIT34 | 同 Source 提交串行并验证发布资格及实际 Metadata Revision；旧候选仅可作为合法历史缓存，不覆盖当前输入结果 |
| SIT35 | 全局 GUID 冲突在提交时统一验证 |
| SIT36 | 多文件原子替换不等于跨文件原子事务；关联保存先准备全部候选及持久恢复记录，优先 roll-forward，检查实际旧/新内容，未知外部内容不自动覆盖，恢复幂等 |
| SIT37 | Sidecar 为持久身份权威，不属于可重建缓存；Manifest 记录对应 Metadata Fingerprint；Source、Sidecar、可重建 Index、Build Record、Runtime Registry 独立；Sidecar 丢失不得按 Content Hash 伪造原身份，可信备份或明确冲突处理；历史构建有效性与当前输入一致性分离；身份数据与派生索引采用不同恢复策略 |
| SIT38 | 提交需要明确的 Crash Recovery 契约 |
| SIT39 | 不可逆提交阶段不得直接取消并遗留半提交状态 |
| SIT40 | 只读 Cooker / CI 不静默修改权威身份记录 |

## 身份匹配与元数据

Source GUID 与随机持久 Asset UUID 独立；Main Asset 只是展示入口。Sidecar JSON v2 保存 source_id、translator/settings/schema、pipeline/overrides、compile settings、main_asset、assets(key,id,type,display_name,evidence,removed)、显式迁移及必要的 prefab 内部身份映射。绝对路径、mtime、物理 offset、加载状态不属于权威记录。字段编码仍为候选。
匹配优先级：显式迁移 → 可靠 Persistent ID → Importer 保证的 Stable Key → 辅助证据（只供诊断）。数组索引、名称、内容相似度不能单独证明身份。可靠一对一复用；明确新增分配 GUID；明确删除保留 Tombstone；歧义停止提交；类型不兼容不得隐式继承。Split/Merge 最多一对一继承，其余新建或 tombstone，不自动重写引用。无永久 Alias。删除后已有 Snapshot 独立保活，旧 Handle 状态为 Removed，不再取得 Current Snapshot；开发期仅由领域 Binding 显式保留旧 Snapshot 或 GPU Binding 并标记过期。恢复遵循 AssetManager 的 Entry incarnation 契约。

## 身份会话与生成物

候选 API：`import_identity_session::resolve<T>(source_object_identity)`、`resolve_generated<T>(generated_asset_key)`、`declare_removed(guid)`、`finalize() -> identity_candidate`。Session 只拥有候选映射，不直接写 Sidecar。`ctx.declare_asset<T>(identity)` 先分配/恢复身份，`ctx.emit(ref, ir)` 后提交拥有型 IR；允许同次导入内部互相引用。Generated key 候选为 producer_instance GUID + source_asset GUID + output_role；Stage Type、Instance、Version 分离，算法升级不自动改变身份。Mip/LOD 等内部数据使用 Chunk ID。Imported Prefab 的 Object/Component ID 需要持久映射，不能以节点路径作为身份；用户修改由 Variant/Instance Override 保存，失效 Override 保留诊断。Move/Rename 连同 Sidecar 保留身份；Duplicate 新建 Source/Asset GUID 并重映射内部引用，外部引用保持；重复 Sidecar 需显式修复。

## 导入事务与恢复

Capture Inputs → Discover → Reconcile → Process/Emit → Write Candidates → Validate → Commit → Publish。候选包含 source_id、input_revision、metadata、IR set、dependencies、diagnostics、prepared immutable outputs。验证全局 GUID、Key、类型、Declare/Emit 完整性、Main Asset、IR ownership、依赖和输入版本。Import 可独立于目标平台 Compile 提交；Runtime Manifest 仅发布满足目标完整性要求的产物。Publication Token 包含 source_id、request_generation、source fingerprint、sidecar revision、plan fingerprint；不同 Source 并行，同 Source 提交串行，全局身份冲突统一验证。过期结果可作为可靠指纹缓存，不得更新权威记录。
提交候选顺序：准备不可变产物及 Sidecar/Manifest → 验证 → 持久化恢复记录 → 原子替换权威 Sidecar → 更新派生索引/Manifest → 标记完成并清理。两次 rename 不是跨文件原子事务。Sidecar 与 Manifest fingerprint 不一致时禁止正常发布；恢复记录驱动完成或重新导入，恢复必须幂等。提交点前允许取消，之后完成或进入可恢复状态。首版不要求完整 WAL 数据库。只读 CI 遇到未登记身份或歧义应报告需要提交的 Metadata 修改，不静默分配。具体持久化、跨进程协调、故障注入及字段编码尚待验证。

## 增量构建

| ID | 契约 |
|---|---|
| IBC01 | Import Key、Compile Key、Package Key 分离 |
| IBC02 | Build Key 与 Content Hash 分离 |
| IBC03 | 使用规范化编码及 SHA-256 生成构建指纹 |
| IBC04 | 不直接 Hash C++ 对象内存布局 |
| IBC05 | Build Key 只包含实际影响结果的输入 |
| IBC06 | Sidecar 按阶段提取相关构建输入 |
| IBC07 | 完整 Sidecar Revision 仍参与提交资格验证 |
| IBC08 | Compile 优先使用单个 Asset IR 的可靠指纹 |
| IBC09 | Package 策略变化不强制重新 Compile |
| IBC10 | Dirty Flag 不作为最终缓存失效依据 |
| IBC11 | 通过受管理 Context 记录实际构建依赖 |
| IBC12 | Source、Reference、Build、Runtime Dependency 分离 |
| IBC13 | Dependency Recorder 归单次 Operation |
| IBC14 | 区分 Lookup Key 与 Final Build Key |
| IBC15 | Cache Hit 前重新验证历史依赖清单 |
| IBC16 | 记录影响结果的 Missing Dependency |
| IBC17 | IO Error 不得转换为 Missing Dependency |
| IBC18 | Source Hash 与实际读取内容来自同一稳定快照 |
| IBC19 | 文件时间戳不能单独作为严格内容指纹 |
| IBC20 | Build Cache Index 与 CAS 分离 |
| IBC21 | CAS Object 发布后不可变；存在不等于完整，验证后复用，损坏隔离修复；Asset GUID、Build Key、Content Hash、Build ID 独立 |
| IBC22 | 先提交不可变产物，再发布 Cache Record |
| IBC23 | 首版缓存完整 Import Result，逐 Stage Cache 延后 |
| IBC24 | 不强制所有 IR 具有磁盘序列化格式 |
| IBC25 | Cooker 负责构建协调，不承担领域转换 |
| IBC26 | Editor 与 CLI 共享构建核心 |
| IBC27 | Runtime AssetManager 不依赖 Cooker |
| IBC28 | 正式构建使用固定输入的 Build Session |
| IBC29 | Session 内候选结果具有独立可见范围 |
| IBC30 | Build Graph 与 Pipeline DAG、CPU Job Graph 分离 |
| IBC31 | 禁止实际构建等待环 |
| IBC32 | 兼容构建目标可以共享 Producer |
| IBC33 | 构建共享不隐式共享事务提交权限 |
| IBC34 | 构建并发、内存、IO 和外部工具分别限额 |
| IBC35 | 不阻塞普通 CPU Worker 等待 IO 或外部工具 |
| IBC36 | CAS GC 采用保留根与有效 Lease 保护，包含 Current/Pinned Manifest、保留 Cache Record、活动 Build/Reader、Recovery Record 和发布候选；Mark/Sweep 优先，持久化引用计数不得作为唯一删除权威 |
| IBC37 | 缓存索引保留策略与 CAS 物理回收分离 |
| IBC38 | 无可靠跨进程协调时仅在确认无活动使用者的独占维护窗口执行物理 GC；删除前验证资格，磁盘不足不得删除作者数据、恢复记录或合法受保护发布 |
| IBC39 | 工具链及影响输出的环境输入必须可追踪 |
| IBC40 | 无法证明缓存正确性的构建允许禁用缓存 |
| IBC41 | 正式 Manifest 发布前验证目标依赖闭包 |
| IBC42 | 首版不实现远程缓存及分布式构建 |

## 构建指纹与依赖跟踪

Import Key: source ID/content, identity mapping, pipeline plan, relevant settings, actual dependencies, toolchain. Compile Key: asset ID/type, per-asset IR fingerprint, compiler plan, settings, target profile, actual build inputs, toolchain. Package Key: artifact manifest, layout, compression, packager version. Content Hash is SHA-256 of actual immutable bytes, not build identity. Canonical encoding must be explicit; absolute path only when semantically relevant. Full Sidecar revision still gates commit. Dirty flags trigger revalidation; downstream reuse depends on actual output fingerprints.
Dependency Recorder is operation-local, automatically invoked by managed Context. Source dependency records content/presence; reference dependency records resolution; build dependency records consumed output; runtime dependency is separate. Lookup Key locates historical records; revalidate recorded inputs and output integrity before hit; miss executes and records Final Build Key. Record missing inputs only on explicit not_found. Stable source snapshot hashes the same bytes consumed by importer; bounded immutable buffer first, large snapshot mechanisms later. Timestamp/size only hints.

## 缓存与内容寻址存储

Build Record holds final key, dependency manifest, output records, implementation fingerprint and record schema version. Import result records source and identity mapping plus asset IR set; compile result records asset, variant and artifact hash. Memory Import Cache first, persistent IR cache optional when stable encoding exists; persistent Compile Cache, Package Cache as needed. CAS stores immutable blobs by SHA-256; temporary write → hash/verify → immutable commit → cache record publication. Existing identical object may be verified and reused, never overwritten. Candidate API `content_store::put_async`, `open_async`, `contains`; existence is not integrity. Directory/database format not frozen. Large output streaming or temporary file commit future.

## 离线构建与会话

Cooker coordinates Import/Compile/Package, dependency graph, cache, single-flight, budgets and diagnostics; Editor/CLI share build core, Runtime independent. Candidate APIs `import_async(import_request)`, `compile_async(compile_request)`, `cook_async(cook_request)` with target profile, roots and options. Release build fixes input view, plan, reflection generation, toolchain, target and dependency resolution; unavailable fixed inputs fail or restart, not silently substitute. Editor incremental commit revalidates inputs. Pinned external manifest plus session-local candidate outputs; no visibility to unrelated sessions before publication. Build Graph nodes are actual Import/Compile/Package operations and targets, distinct from stage DAG and runtime graph; dynamic wait edges checked for cycles. Compatible producer sharing conservative within compatible session/environment; no implicit identity mutation or commit permission transfer. Separate import/compile concurrency, working set, IO, external process and CAS write limits; no ordinary CPU worker blocking. Validate target dependency closure before publishing manifest.

## 保留与可复现性

CAS GC: retention roots include current/pinned manifests, retained cache records, active build sessions/readers/version leases. Evict cache records by policy then mark/sweep objects, revalidate active leases before deletion. No reliable cross-process coordination means exclusive maintenance window only. Explicit cleanup, capacity and basic LRU/time policy first. Track toolchain, seeds, environment inputs, canonical ordering; avoid timestamps/absolute paths in output where not required. Cache correctness distinct from byte reproducibility; disable caching if inputs cannot be tracked or reuse correctness cannot be proved. Remote cache, distributed build and per-stage cache deferred.

## Play Build Input（A03-D01）

以固定磁盘输入及不可变 Document Overlay 构建，Overlay 按资产身份优先，不改变 GUID 或源文件。复用 Resolver/Cook；Play 独立逻辑 Artifact Set/Manifest，不覆盖正式磁盘构建发布映射；相同内容可复用底层缓存，构建键必须反映实际输入。Overlay 不默认实现为 VFS Provider。见 [Editor](editor.md)。

## C01 物理归属

可复用资产构建归 tools/asset/，CLI 归 tools/assetc/；不依赖 Editor UI 或默认完整 Runtime。

## Imported Prefab 重导入验收

对 SIT24–26，保留源身份后重命名并重排节点，核对 Asset、Object、Component 身份及对应 Override。再删除一个源组件并添加同类型新组件，检查旧目标产生冲突，原 Override 仍可定位。区分导入产物更新成功和下游 Variant 仍有冲突，后者不得静默通过正式 Cook。构建依赖需覆盖实际参与展开的 Base 与 Nested 来源，重新计算受影响的合成结果。已展开的来源不因此成为每次 Runtime 实例化都要加载的资产。见 [嵌套实例与场景切换](scene-prefab.md)。

### 未保存的传递依赖

场景 S 的磁盘记录引用 P，未保存的 P 把依赖从 M1 改成 M2，M2 也有未保存修改。按本次冻结的输入解析 P，再访问 M2 的相应版本。仅沿磁盘上的旧依赖列表收集 Overlay 会漏掉 M2。不得仅因 M1 仍在缓存就使用旧关系。若另一条有效路径仍引用 M1，则它仍是输入。

可先捕获一致的文档快照索引，再按实际解析结果选择依赖。发现新的磁盘依赖时须能证明其属于同一输入集合。若只保留路径而无法重取捕获时的内容，停止该次准备并明确重新捕获，不能混用后续修改。具体快照存储形式待验证。测试时核对实际输入版本、目标配置、产物依赖清单、缓存复用与正式映射不变，见[编辑、保存与 Play](editor.md)。
