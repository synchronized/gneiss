<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 资产需求、版本发布与关闭

[目标设计](README.md) · [分块读取与驻留预算](asset-streaming.md) · [逻辑产物与物理包](artifact-format.md) · [宿主、执行域与关闭](runtime-lifecycle.md)

两个消费者可以等待同一次加载。一个消费者取消后，另一个仍可获得结果。热更新失败时检查旧版本是否仍可读。

## 需求与发布约束

1. GAI01 显式 Demand / Observer 替代 use_count 推断。
2. GAI02 条件 Detach 与发布权验证。
3. GAI03 优先复用 Caors 单次完成及观察机制。
4. GAI04 Active Wait Graph 与 Version Retention Graph 独立。
5. GAI05 固定版本依赖随实际版本寿命保留。
6. GAI06 Ready / Retry / Admission 队列有明确容量策略。
7. GAI07 观察终态与实际后端终态分离。
8. GAI08 保留源字节 Hash、依赖路径及加载诊断。

## 依赖与所有权

- AD01 Identity Only / Live / Pinned 分别表示逻辑身份、最新版本驻留、固定版本所有权。
- AD02 Required/Optional/Reference 与绑定策略正交；准备条件独立，Required+Identity Only 不保证后续驻留；领域 readiness 由领域服务解释。
- AD03 Payload 默认保存逻辑 Ref，必要 Lease 由 Version Record 或 Domain Binding 持有。
- AD04 Render/Physics 等领域独立构造兼容候选组合，验证成功整体发布，失败保留旧组合。
- AD05 Import Manifest、单 Asset Version、Domain Binding 三层发布事务不互相替代。
- AD06 操作级 Read Session 首次解析固定 Snapshot，重复访问同一资产复用版本；不保证不同资产同一 Manifest。
- AD07 Manifest-pinned Session 固定不可变 Manifest Generation，Cooker 记录实际输入指纹；历史产物需保留。
- AD08 Handle 保活 Entry，Snapshot 保活 Version，不要求保活 Entry。
- AD09 类型化 Version Storage + 擦除共享所有权，完整控制块保活 Payload、预算、依赖、注册代及代码；先销毁 Payload，再释放依赖/预算/代码凭证。
- AD10 Handle 不提供原生指针或 operator->；显式取得 Snapshot 后只读访问，借用不得超过 Snapshot 寿命。
- AD11 Handle 有效性与 Ready 分离；try_snapshot 为实际获取，ready 仅状态提示，不假定检查后状态不变。
- AD12 显式 Residency Lease；Handle 副本允许共享逻辑需求，独立 acquire 可建立新需求。
- AD13 Manager 关闭后 Handle 停止加载及跟随，释放不得访问已销毁 Manager；独立拥有的 CPU Snapshot 可继续读取，前提是 allocator/代码/依赖有效，不保证 GPU 服务存活。
- AD14 允许逻辑引用环，禁止不可回收强所有权环，检测所有实际等待环（含 Optional）；诊断历史版本保留原因。
- AD15 acquire 建立持续驻留需求并可触发加载；load_async 一次异步加载返回 Snapshot；find_resident 仅查询不触发 IO。
- AD16 load_async 默认固定解析时目标 Artifact Revision，等待期间不静默切换新版本；最新目标需显式策略。

## 所有权契约

| ID | 契约 |
|---|---|
| AOM01 | 沿用 asset::ref、asset::handle、asset::snapshot 命名；B02 下 ref 非拥有身份，handle 依 AOM06/16 保活，snapshot 依 AOM11–14 固定版本，不以通用后缀改变领域语义 |
| AOM02 | Ref 仅表达持久化 GUID 身份 |
| AOM03 | Ref 不保存 Manager、Entry 或 Payload 指针 |
| AOM04 | Ref 不提供隐式加载 |
| AOM05 | Ref 空值与资产存在性分离 |
| AOM06 | Handle 保活 Entry 及持续驻留需求 |
| AOM07 | Handle 跟随最新成功发布版本 |
| AOM08 | Handle 不直接提供 Payload 指针访问 |
| AOM09 | Handle 有效性与 Ready 分离 |
| AOM10 | Current Version 与 Loading State 分离 |
| AOM11 | Snapshot 保活固定不可变 Version |
| AOM12 | Snapshot 保活实际生命周期依赖 |
| AOM13 | 允许 shared_ptr aliasing 实现类型化版本访问 |
| AOM14 | Snapshot 提供只读 Payload 访问 |
| AOM15 | 驻留需求不使用 shared_ptr use_count 判断 |
| AOM16 | Handle 副本共享逻辑 Residency Lease |
| AOM17 | 独立 acquire 可以建立独立驻留需求 |
| AOM18 | CPU Handle 只保护约定基础数据 |
| AOM19 | Streaming Chunk 与 GPU Residency 独立 |
| AOM20 | acquire 建立持续驻留需求 |
| AOM21 | load_async 返回固定目标版本 Snapshot |
| AOM22 | find_resident 不触发 IO |
| AOM23 | 不每帧重复建立无变化的驻留需求 |
| AOM24 | Component Description 默认使用持久化 Ref |
| AOM25 | Runtime Component 按领域选择 Ref、Handle 或 Binding |
| AOM26 | 不强制同时保存重复 Ref 和 Handle |
| AOM27 | 复杂 Binding 首版由领域定义 |
| AOM28 | 不建立统一 Asset Payload 基类 |

## 身份与寿命

`asset::ref<T>` 仅拥有 caors::guid，nil 表示空引用；序列化只保存 GUID，类型由 Schema/Registry 验证。empty 不代表存在性查询。无全局 Manager 或隐式加载。Entry 保存稳定身份、类型、当前版本、加载状态、错误及需求；Manager 管理 Entry。Handle 共享 Entry 与逻辑 Residency Lease，Snapshot 独立保活 Version，不要求保活 Entry。Manager 关闭后 Handle 停止加载及跟随，释放不得访问已销毁 Manager；CPU Snapshot 仅在必要 allocator、代码及依赖寿命满足时可继续读取，不保证 GPU 服务存活。

## 候选接口

```cpp
namespace gneiss::asset {
template<class T> class ref {
public:
    ref() noexcept = default;
    explicit ref(caors::guid id) noexcept;
    caors::guid id() const noexcept;
    bool empty() const noexcept;
private:
    caors::guid id_;
};
template<class T> class handle {
public:
    ref<T> reference() const noexcept;
    bool empty() const noexcept;
    asset_status status() const;
    bool ready() const;
    std::optional<snapshot<T>> try_snapshot() const;
    void reset() noexcept;
};
template<class T> class snapshot {
public:
    explicit operator bool() const noexcept;
    const T* get() const noexcept;
    const T* operator->() const noexcept;
    const T& operator*() const noexcept;
    ref<T> reference() const noexcept;
    asset_revision revision() const noexcept;
};
class manager {
public:
    template<class T> result<handle<T>> acquire(ref<T>, request_options = {});
    template<class T> task<asset_result<snapshot<T>>> load_async(ref<T>, request_options = {});
    template<class T> std::optional<snapshot<T>> find_resident(ref<T>) const;
};
}
```

类型名、Result/Task、错误及 cancellation 参数为概念示例，直接复用实际 Caors API，不建立通用包装层。Handle 可复制/移动；不提供 get/operator->/operator*。ready 只是提示，try_snapshot 才实际取得版本。Snapshot 的裸借用不得超过其寿命，const 不自动保证线程安全。load_async 默认固定解析时目标 Artifact Revision，不静默切换；find_resident 不启动加载。

## 版本存储

类型化 storage 包含 version_record 和 T payload，可用 shared_ptr aliasing 暴露 const T。控制块保活必要 Artifact Lease、依赖版本、预算、Reflection Generation、代码和 allocator。先销毁 Payload，再释放依赖/预算/代码凭证。不得形成不可回收强所有权环。最后共享引用不保证在创建线程释放；按 Payload、allocator、代码亲和性选择直接或领域延迟析构，可靠接纳并 Drain。控制块 allocator 覆盖最后弱引用释放后的实际控制块回收，不使用寿命不足的 World Arena。具体实现及析构执行域待验证。热更新成功才替换 Current；失败保留旧版本，错误关联操作。旧 Snapshot 不变。Current 是否存在与 loading/failed 独立。

## 驻留

Entry 的共享引用计数不是驻留需求。独立 acquire 建立逻辑 Lease，复制 Handle 共享 Lease，最后副本释放撤销需求。实际 Lease 布局与同步待定。强需求保护已发布基础数据，普通资产基础数据可为完整数据；流式 Chunk 与 GPU 独立。驻留获取与驱逐须同步，不可仅凭原子计数检查。Component 初始化或绑定变化时 acquire，System 每帧只取 Snapshot。

## 组件接入

Description 默认保存 ref；持续使用的 Mesh Renderer 等保存 handle；按需加载的 Prefab Spawner 可保存 ref；Render Frame Packet 可保存 snapshot。Adapter 负责解析、准备、安装，遵循 World Transaction 契约。正常 Handle 可通过 reference 恢复身份，不强制重复存储。缺失资产、Fallback、兼容组合可使用领域 Binding（desired ref、active handle、request revision）；不提前抽象通用 asset_binding&lt;T&gt;。Payload 为普通领域类型，不继承通用 Asset 基类。

## 验证与未决问题

验证 Ref 序列化及空值、精确类型匹配、Handle copy/move/lease release、独立 acquire、热更新成功/失败、Snapshot 跨版本及关闭寿命、驻留与驱逐竞争、预算与依赖释放顺序。缺失资产 Entry、跨线程 acquire、Entry 回收、Single-flight key 与 Publication Token 见本页「资产条目与共享加载」；未进行源码审计、编译或压力测试。

## 资产条目与共享加载

| ID | 契约 |
|---|---|
| AES01 | Asset Registry 与 Runtime Entry 分离 |
| AES02 | Runtime Entry 按需创建 |
| AES03 | Entry Identity 由 GUID 与 Result Variant 决定 |
| AES04 | 只有影响结果语义的参数才成为 Variant |
| AES05 | Priority 不作为默认 Single-flight Key |
| AES06 | 区分 Registry Generation、Artifact Revision、Publication Generation、Attempt 和 Version Identity |
| AES07 | Single-flight 按规范化实际加载目标共享 |
| AES08 | Registry Generation 不无条件成为 Single-flight Key |
| AES09 | 相同规范化实际加载目标共享 Producer 和 Completion；Producer 由 AssetManager 管理，不属于单个 World；不同结果 Variant 不共享，普通 Priority、World/Waiter Identity 不默认进入 Key |
| AES10 | 不同 Waiter 保留独立取消语义；Producer、Waiter、Residency Demand、Snapshot 独立。最后 Waiter 撤销后按剩余驻留、依赖、缓存策略及实际可取消阶段决定 Producer 是否继续；不可撤销 GPU 工作仍须安全完成 |
| AES11 | 一个 Entry 可以关联多个不同目标的 Operation |
| AES12 | 首版优先使用 Entry 内部 Operation Map |
| AES13 | Operation 与 Entry 生命周期分离 |
| AES14 | 加载完成与 Current Publication 分离 |
| AES15 | Publication Token 验证当前发布资格 |
| AES16 | 过期候选不得覆盖 Current |
| AES17 | 合法的旧目标结果可以服务固定版本等待者 |
| AES18 | 单 Asset Version 原子切换；消费者固定兼容依赖版本组合，独立准备及发布 Binding，失败保留合法旧组合；不强制立即切换，不建立全局 Multi-Asset Transaction |
| AES19 | Current Version 与 Loading State 独立 |
| AES20 | Error Record 关联加载目标及 Attempt |
| AES21 | 旧 Operation 错误不得覆盖当前目标状态；Reload 失败与 Current Version 可用性独立，失败不得伪装成成功或使有效旧 Snapshot 失效（B05-D03.5） |
| AES22 | 首版 Entry 控制状态采用 Game / Control Domain 单写入 |
| AES23 | Worker 构建候选，不直接修改 Entry 控制状态 |
| AES24 | Snapshot 获取支持同步后的跨线程访问 |
| AES25 | 同步 acquire 首版限定 Control Domain |
| AES26 | Handle 独立实例允许跨线程复制和释放 |
| AES27 | Lease 释放不阻塞等待 Control Domain |
| AES28 | 首版不存在的资产采用 Strict Acquire |
| AES29 | Missing Reference 由领域 Binding 保留 |
| AES30 | Entry 与 Version 可以独立回收 |
| AES31 | Entry 重建不得导致身份及版本混淆 |
| AES32 | 残留 Handle 不阻止 Manager 关闭；释放不得访问已销毁 Manager |
| AES33 | Manager 关闭后残留 Handle 不获取新 Snapshot；既有 CPU Snapshot 按实际 Payload、Allocator、预算、代码及依赖寿命独立保活，不默认拥有整个 Manager |

### Identity and operation

Registry 描述定位信息，Entry 描述运行时状态；按需创建，不预分配全部 Registry 记录。Entry 分组保存 identity、current、desired target、publication generation、active operations、residency、diagnostics、closed。类型须验证持久 Type GUID 与 Native Type。Entry key 为 GUID + Result Variant；平台或 CPU 保留策略仅在改变结果时进入 variant；priority、waiter、World 不进入 key，GPU Device 通常属于 Render key。固定单 variant 可简化实现。

```cpp
struct entry_key { caors::guid id; variant_key variant; };
struct load_key { entry_key entry; artifact_revision artifact; };
struct publication_token { entry_identity entry; uint64_t generation; artifact_revision target; };
```
以上为概念结构。实际 load key 必须覆盖影响结果的依赖、Loader 配置及 Schema；Registry Generation 固定解析上下文，但兼容目标可共享，不因 Registry Generation 改变而无条件重载。Entry 内部 operation map 按目标索引；Operation 保存 attempt、locator、reflection generation、依赖准备、shared completion、cancellation、demand、candidate。相同目标共享 Producer，独立 waiter 取消；priority 可按有效需求提升，实际传播待验证。不同目标可并行；强制重建 attempt 策略待定。

### Publication and diagnostics

Resolve Target -> Load/Decode -> Validate -> Finalize Version Storage -> Eligibility Check -> Publish Current 或仅交付合法固定版本等待者。校验 Entry incarnation、目标、generation、admission；旧结果不覆盖 Current，关闭遵循取消与 Drain。单版本切换原子可见，旧 Snapshot 不变；Import Manifest、CPU Asset Version、Domain Binding 三层事务独立。Current 是否存在、当前目标 loading（idle/queued/loading/failed）、demand、closed 分离。热更新失败保留旧版本。错误关联 target 与 attempt，旧错误只作诊断，不覆盖当前状态。版本身份不得因 Entry 回收重建而混淆，具体编码待定。

### Execution and residency

Game/Control Domain 串行创建 Entry、接纳 Operation、发布、驱逐、管理需求及关闭；Worker/IO 读取、解码、构建候选并提交完成。Snapshot 获取安全同步（atomic shared_ptr 或短锁，未冻结）；find_resident 同步查询不触发 IO；client.load_async 跨执行域接纳，manager.acquire 同步限定 Control Domain。独立 Handle 实例可跨线程复制/移动/释放，同一对象并发修改不保证。最后 Lease 释放不阻塞且不得访问已销毁 Manager；需求接纳与驱逐同步，具体计数/通知实现待定。

### Missing, reclamation and shutdown

不存在或类型不匹配的资产严格拒绝 acquire；存在但未加载或加载失败可拥有 Handle。Editor 通过领域 Binding 保存 desired ref 与诊断。Entry 回收要求无有效需求、无依赖 Entry 的在途操作、Current 已驱逐、无身份保留需求、必要完成已处理；独立 Snapshot 不阻止 Entry 回收。关闭接纳 -> 取消 -> Drain -> Close Entries -> 释放 Manager map/cache。残留 Handle 安全观察 Closed，不再取得新 Snapshot，释放不访问已销毁 Manager。既有 CPU Snapshot 按实际依赖寿命保活。

正式删除与加载失败分离。Registry 发布 Removed 后，已有 Handle 保留身份但不再提供 Current；try_snapshot() 返回空，ready() 为 false，新 acquire/load_async 报 Removed（无登记则 Missing），find_resident 不返回旧版本。删除前取得的 Snapshot 按实际依赖继续有效；领域 Binding 可显式保留旧 Snapshot/GPU Binding 并标明过期，或使用占位，不允许 Manager 隐式回退。普通热更新失败仍保留合法旧 Current。

恢复同一可靠身份时，若 Manager 开放且原 Entry incarnation 尚有效，可以重新接纳其仍有效的驻留需求；终止 Entry 或 Closed Manager 的旧 Handle 不得自动绑定新 incarnation。恢复不是复用 GUID 给其他资产。具体恢复触发、删除与在途固定目标交付的线性化及回收策略待验证。删除与 Snapshot 获取必须同步，删除发布之后不得通过旧 Handle 新取旧 Current；过期 Producer 不得重新发布 Current。

### Verification

测试同目标三 waiter 单次 IO/Decode、不同目标并发、乱序完成/失败、固定旧版本交付、同内容跨 Registry 代复用、依赖目标不同不误合并、独立取消、Lease 释放与驱逐竞争、Entry 重建、关闭与跨线程 Snapshot 获取。增加删除前后 Snapshot 获取、删除与在途发布竞争、同身份恢复、终止 Entry 不复活、关闭后恢复拒绝测试。具体 Caors API、Variant 编码、同步、Lease 及 Version Identity 尚未验证。依赖准备、等待图和 Loading Pipeline 见本页「依赖准备」。

## 依赖准备

| ID | 契约 |
|---|---|
| ADP01 | 资产 Ref 不隐式表达加载依赖 |
| ADP02 | Requirement、Binding、Preparation Stage 分离 |
| ADP03 | Required Dependency 必须在必要阶段成功准备 |
| ADP04 | Optional Dependency 失败由显式策略处理 |
| ADP05 | Reference 默认只记录逻辑身份 |
| ADP06 | Identity Only 不建立持续驻留需求 |
| ADP07 | Live 建立持续驻留需求，不固定版本 |
| ADP08 | Pinned 保活具体依赖版本 |
| ADP09 | Dependency Policy 由使用者定义，不存入 Ref |
| ADP10 | 验证 Dependency Policy 组合合法性 |
| ADP11 | 正式 Artifact 优先携带已确定的依赖信息 |
| ADP12 | Reflection 发现引用，领域策略解释依赖 |
| ADP13 | Loader 可以显式补充依赖 |
| ADP14 | Manager 固定编排 Runtime Loading Pipeline |
| ADP15 | 首版不建立通用可插拔 Loading Pipeline Framework |
| ADP16 | Loader 不直接修改 Entry 控制状态 |
| ADP17 | Loader 通过受管理的 Context 访问依赖 |
| ADP18 | 动态依赖请求不得绕过 Manager |
| ADP19 | Active Wait Graph 使用实际 Operation Identity |
| ADP20 | 所有实际等待关系均参与等待环检测 |
| ADP21 | 首版允许使用 DFS 检测等待环 |
| ADP22 | 普通逻辑引用环允许存在 |
| ADP23 | 禁止不可回收的强保活关系环 |
| ADP24 | 首版不实现通用循环垃圾回收 |
| ADP25 | CPU Asset Ready 与 Domain Ready 分离 |
| ADP26 | Domain Binding 独立验证兼容版本组合 |
| ADP27 | Ownership Strategy 不隐式决定 Reload Policy |
| ADP28 | 首版不实现通用递归 Reload Framework |
| ADP29 | 保留 Operation Read Session 与 Manifest-pinned Session |
| ADP30 | 影响构建结果的依赖版本参与有效加载目标判断 |
| ADP31 | 无法证明加载目标兼容时不共享 Producer |
| ADP32 | 依赖准备考虑输入输出 Working Set |
| ADP33 | 不阻塞 Worker 等待依赖或内存预算；等待图、强保活图、构建依赖图独立；动态等待边登记、检测及清理，预算持有须有明确进展或失败策略，优先准备依赖再申请大型临时缓冲 |

### Policy

Requirement: required/optional/reference；Binding: identity_only/live/pinned；Stage: before_decode/before_publish/deferred。Required 不得 deferred；Reference 仅 identity_only + deferred；Pinned 不得 deferred。Optional 可等待但失败按显式策略处理。Required + Identity Only 可临时使用 Snapshot，构建后不保活；Required + Pinned 保留具体版本；Optional + Live + Deferred 可非阻塞建立需求。Policy 属于消费者而非 Ref。候选 descriptor 包含 asset_id、expected_type GUID、policy；字段编码待定。Cooked Artifact 优先依赖表；Serialization Plan 发现 identity reference，不推断 Required；Loader 可解析 metadata 后补充。

### Loading orchestration

Resolve Target -> Open Artifact / Header -> Discover Dependencies -> Prepare Decode Dependencies -> Decode / Build Candidate -> Prepare Publication Dependencies -> Validate & Freeze -> Publish / Complete。逻辑阶段不等于独立 Job；独立读取与依赖准备可并行。Manager 管理 single-flight、预算、依赖、Version Storage、发布资格；Loader 解释内容并构建候选，不修改 Entry。dependency_view 提供已准备 Snapshot 或受 Context 寿命约束的只读访问；动态 ctx.require 由 Manager 识别父 Operation、解析目标、共享 Producer、登记等待边、检测环、等待并清理边。首版优先预声明。

### Graphs

逻辑依赖图、Active Wait Graph、Retention Graph、Import Build Graph、Caors CPU Job Graph 分离。等待节点为实际 Operation Identity（Entry incarnation、target、attempt）；跨独立协程也可能形成环。Control Domain 串行检查及添加边 A->B：若 B 可达 A 则拒绝；首版 DFS。所有实际等待含 Optional 均参与；Optional 环按失败策略处理，Required 传播失败；完成、取消均清理边。普通 GUID 环允许；禁止不可回收强保活环，发布前验证新增关系，Live 涉及 Entry/current、Pinned 涉及 Version，采用下文 Retention Graph 的 Entry / Version 模型及候选图验证；无通用 GC。

### Readiness, reload and consistency

CPU Ready 表示构建、Required 准备、验证完成；不保证 GPU/Physics/Audio Ready。Material 可只保存 Ref，Render Binding 固定兼容版本并独立发布，失败保留旧组合。Identity 默认不触发父重载，Live 跟随，Pinned 保持；Derived Data 按实际输入决定失效，Reload Policy 独立，不自动递归。Operation Read Session 首次解析固定版本；Manifest-pinned Session 固定 Manifest。影响构建的依赖输入进入有效目标，初始解析与有效构建目标分离；无法证明兼容时保守不共享，不提前优化跨 Registry Generation 合并。

### Budget and verification

尽可能先准备依赖再分配大型 Decode Buffer；不持有不必要临时数据跨等待。预算不足明确失败、释放或重排阶段，不阻塞 Worker，不引入全局 Working Set Reservation Framework。验证 Required/Optional 失败、跨独立 Producer 等待环、取消清边、强保活环、版本目标不误合并、热更新及预算不足。Retention 并发清理实现、动态 Context API、Caors 接入、编译与压力测试待验证。下一轮 Loader & Registration。

## 加载器与注册

| ID | 契约 |
|---|---|
| ALR01 | Asset Type、Importer、Compiler、Loader、GPU Builder 分离 |
| ALR02 | 复用 Meta Type GUID 作为持久化资产类型身份 |
| ALR03 | Metadata 描述资产类型静态事实 |
| ALR04 | Loader 操作通过 Capability Contract 表达 |
| ALR05 | 不建立第二套独立 Asset Type Registry |
| ALR06 | 通过 Registration Context 注册资产类型 |
| ALR07 | Asset Type Catalog 从冻结 Registry 派生 |
| ALR08 | Catalog 归 Reflection Generation 管理 |
| ALR09 | 注册过程不访问运行时服务 |
| ALR10 | Loader 首版采用 Inspect + Build 逻辑模型 |
| ALR11 | 简单 Loader 可以使用默认 Inspect |
| ALR12 | Load Plan 属于单次 Operation |
| ALR13 | Load Plan 不强制持久化反射注册 |
| ALR14 | 使用模板 Loader Model 生成不可变擦除 Ops |
| ALR15 | 优先复用 Caors 已有拥有型擦除设施 |
| ALR16 | Inspect Context 与 Build Context 按需提供能力 |
| ALR17 | Loader Context 不作为 Service Locator |
| ALR18 | Loader 通过 Artifact Reader 访问数据 |
| ALR19 | Loader 不感知 Artifact 物理存储位置 |
| ALR20 | 通用存储压缩与领域数据编码分离 |
| ALR21 | Loader 返回候选对象而不是已发布 Snapshot |
| ALR22 | Manager 与 Model 负责 Version Storage 最终构建 |
| ALR23 | 不强制所有 Asset Payload 可移动 |
| ALR24 | 支持基于 Serialization Plan 的 Reflected Loader |
| ALR25 | Reflected Loader 不自动将所有 Ref 视为 Required |
| ALR26 | 支持专用 Custom Loader |
| ALR27 | Loader 静态定义不持有运行时服务状态 |
| ALR28 | 可变构建状态属于 Operation 或明确领域服务 |
| ALR29 | CPU 密集型解码显式使用 Caors 执行设施 |
| ALR30 | Reflection Generation 发布前验证 Loader 契约 |
| ALR31 | 首版每种 Runtime Asset Type 使用一个默认 Loader |
| ALR32 | Meta Schema、Cooked Schema、Container Version 分离 |
| ALR33 | Runtime 不强制链接 Importer、Compiler 等 Editor Ops |

### Registration and catalog

Metadata 保存 domain、residency、cooked_schema_version 等静态事实；Loader Ops 迁移至 Capability，覆盖历史 type_extension 中 Loader Metadata 表达方式。register_asset<T, Loader>(registration_context&, options) 注册静态定义并收集必要 serialization roots；默认 reflected_loader 仅在满足序列化契约时启用。冻结后派生 asset_type_catalog，按 Type GUID / Native Type 查询；不等于按 Asset GUID 查询的 asset::registry。Catalog 借用同一 Reflection Generation 内定义，Operation 保活 Generation。Runtime 类型必须有唯一默认 Loader，支持多个 schema 可由该 Loader 声明；Build-only 类型可无 Loader。拒绝类型不匹配、缺失 Ops/Plan、无效或冲突定义。Importer/Compiler/GPU Builder 独立，不要求 Runtime 链接构建工具。

### Candidate API (illustrative)

```cpp
struct texture_loader {
    using plan_type = texture_load_plan;
    static task<result<plan_type>> inspect_async(inspect_context);
    static task<result<texture_asset>> build_async(build_context, plan_type);
};
struct loader_ops {
    task<result<inspected_asset>> (*inspect_async)(inspect_context);
    task<result<asset_candidate>> (*build_async)(build_context, inspected_asset);
};
```
Model<T, Loader> 编译期验证并生成不可变 Ops；inspected_asset 拥有擦除 Plan、依赖描述和可选 Working Set 估计。Plan 不强制反射；优先核验 Caors meta::any 能否支持临时拥有型对象，不为此强制持久化 GUID。简单 Loader 可使用默认 Inspect。Inspect 读取 Header/Metadata、发现依赖、验证 schema；Manager 准备 Before Decode 依赖；Build 消费 Plan、依赖及 Chunk 构建候选；Manager 准备发布依赖并验证、Freeze、检查发布资格。动态依赖仍通过受管理 Context。

### Context, storage and execution

Inspect Context 提供 Reader、identity、revision、variant、cancellation、必要 Generation 寿命；Build Context 提供 Reader、dependency_view、取消、按需预算和 CPU 执行设施。无 World、完整 Application、Manager 或 GPU Device 服务定位器。Reader 隐藏 Loose/Package/HTTP/Memory 位置；Container Block 压缩、Artifact Chunk 压缩与领域编码（BC7/ASTC、动画、音频）分离。Loader 定义无运行时可变状态；Plan、scratch、decoder 属于 Operation 或明确同步的领域服务。CPU 密集型工作显式调度至 Caors；co_await 不保证切换执行域；发布由 Control Domain 执行。

### Candidate ownership and validation

Loader 返回拥有型候选而非 Snapshot；Model/Manager 验证类型、依赖、Backing、预算、代码寿命，构建 Version Storage 并同步发布。Freeze 不仅是 const 转换，禁止未经授权可写别名。默认 Model 可先支持可移动 T，不可移动类型可按需直接构造拥有型 Storage。Reflected Loader 使用 Serialization Plan 并验证领域不变量；Ref 默认只表达身份。Custom Loader 支持 Mesh、Texture、Animation 等；Streamable Texture 不必读取全部 Mip。Meta Schema、Cooked Schema、Container、Package、Loader Implementation 版本各自独立。

### Verification

待核验 Caors Capability/any API、非移动 Payload 构造、精确 Ops 签名、并发 Decoder 和析构寿命。测试注册冲突、类型/schema 不匹配、默认 Inspect、依赖准备、候选失败及过期发布。尚未源码审计、编译或压力测试。下一轮 Import / Compile Pipeline，沿用历史 IP01–IP15、SI01–SI15。

## Retention Graph

| ID | 契约 |
|---|---|
| RG01 | 普通 Asset Ref 允许形成逻辑引用环 |
| RG02 | Active Wait Graph 与 Retention Graph 分离 |
| RG03 | Retention Graph 根据实际强保活关系建立 |
| RG04 | Required / Optional 不直接决定保活关系 |
| RG05 | Retention Graph 使用 Entry 和 Version 两类节点 |
| RG06 | 节点身份复用 Entry Incarnation 和 Version Identity |
| RG07 | Entry → Current Version 纳入保活关系验证 |
| RG08 | Live Dependency 表达 Version → Entry |
| RG09 | Pinned Dependency 表达 Version → Version |
| RG10 | 禁止形成不可回收的强保活环 |
| RG11 | 首版不实现通用 Asset Garbage Collector |
| RG12 | Retention Graph 由 AssetManager Control Domain 管理 |
| RG13 | 不建立独立全局 Retention Graph Service |
| RG14 | 首版使用 DFS 进行循环检测 |
| RG15 | 批量变更根据完整候选图验证 |
| RG16 | 热更新重新验证 Current 切换产生的关系 |
| RG17 | 循环检测失败不得替换合法旧 Current |
| RG18 | 固定版本结果交付也必须验证保活关系 |
| RG19 | Dependency Context 记录实际长期保活关系 |
| RG20 | 不通过 Meta 自动推断 C++ 强所有权 |
| RG21 | Loader 不得隐藏未经管理的强资产依赖 |
| RG22 | Retired Version 继续保留实际存在的依赖边 |
| RG23 | 依赖边在实际保活关系结束后移除 |
| RG24 | 删除及恢复遵循相同的保活关系验证契约 |

### 模型与发布

图仅记录身份及边，不额外拥有节点。Entry→Current、Version→Entry（Live）、Version→Version（Pinned）均参与验证；identity_only 无长期边，Required 仅表示准备成功条件。外部 Snapshot 固定 Version，不要求 Entry 存活。Control Domain 串行验证及提交边变化与 Current 切换。候选图先移除本次替换的 Current 边，再加入所有候选边；不得移除仍由旧 Version 实际持有的边。DFS 检查目标是否可达来源，或对完整候选图进行环检测，单次遍历 O(V+E)。拒绝环时保留合法旧 Current；未发布但交付固定 Waiter 的 Version 也必须先验证。删除移除 Current 边，恢复重新验证。

### 内部候选 API

```cpp
class retention_graph {
public:
    result<void> validate(const retention_change_set&) const;
    void commit(prepared_retention_change&&) noexcept;
};
```

节点使用实际 incarnation / version identity；Change Set 表达边增删。准备阶段预留提交所需存储，具体 prepared change 生成接口待验证。Dependency Context 显式记录 retain_pinned / retain_live（候选命名），不得隐藏强资产依赖；不依赖 Meta 扫描。候选失败清理自身依赖；实际保活结束才移除边，跨线程释放通知须由 Control Domain 安全处理，不能因延迟通知错误删除新 incarnation 的边。候选及在途临时所有权的精确登记、释放竞态、关闭后残留 Snapshot 的图状态寿命仍需原型验证。

验收：逻辑环允许；Pinned / Live / 混合环拒绝；热更新替换边按完整候选图验证；旧 Snapshot 保留边；固定目标交付验证；删除恢复验证；并发释放及关闭无泄漏。尚未编译或测试。

## Caors Async 接入（CAE01–09、16）

共享加载使用 shared_operation，领域 operation state 保留；Task 单消费者，非移动 payload 通过拥有句柄或稳定存储交付。共享等待取消不等于生产者取消。

## CAE29–31 Control 部署

首版 Game Thread Control，合法域内同步 acquire；跨线程使用异步请求。Manual Executor 在宿主明确推进点执行；后台 Serial Control 后续按需扩展，不要求首版并发 Entry Map。挂起后重新验证 incarnation/revision/publication token。

## A04.6 CPU Asset Snapshot 与 GPU Representation 生命周期边界

本节协调 AOM11–14、AOM18–19、RND16–18、GSI02–14、GRO 与 GSR；不引入第二套资源生命周期管理器。

- `asset::snapshot<T>` 固定保活 CPU Asset Version 及该版本实际需要的 CPU 依赖；它不拥有 GPU Device、GPU Allocation 或 GPU Binding，也不保证 GPU 服务在 Manager/Device 关闭后继续可用。
- Gneiss 的 GPU Asset Manager 按 Device Scope 管理 CPU Asset Version 到 GPU Representation/Binding 的派生关系、需求、优先级及驱逐策略。GPU Representation 有自己的 Device Epoch、Representation Generation、Residency/Binding Revision。
- Granit 是 GPU Allocation、录制资源依赖、Submission 保活、GPU Completion 与物理 Retirement 的唯一权威者。Gneiss 不建立第二套 Fence、Last-use Serial 或 GPU Retirement Manager。
- Render Sync Packet 只声明持续需求时可携带拥有型 Asset Ref。若提取值依赖某一具体版本，则固定相应数据与必要依赖。Render Snapshot 固定选中的实际表示和 Binding 版本；GUID 或可变 Current 指针不能替代版本保活。见[场景同步、视图与资源释放](rendering.md)。
- 录制阶段建立的资源依赖，在成功提交时转移到对应 Submission 的在途保活记录。不同 View / Submission 各自建立实际使用关系；同一 GPU 资源可由多个 Submission 同时保活。
- Asset Hot Reload 只切换逻辑 Current / Binding。旧 CPU Snapshot、Render Snapshot、Recorded Command 和已接纳 Submission 各自按自己的生命周期释放，不因新版本发布而提前失效。
- GPU Completion 只证明相应 GPU 工作已完成；Presentation Release 是独立边界，不得把窗口呈现完成与资源可安全回收混为一谈。只有资源不再被 CPU 录制/借用、任何在途 GPU Submission 均已达到安全完成条件，且 Backend 允许销毁时，才可实际回收。
- Device Lost 的终态通知不自动证明 Native Resource 可以安全销毁；按 Granit Backend 的设备丢失清理契约处理。

**关键区分：** Asset Version、GPU Representation、Render Snapshot、Submission Retention、Presentation Acquisition 各自有独立身份和生命周期；不得用单一引用计数或单一 Frame Index 替代这些边界。

## 资产关闭竞争与释放

按 AES、AS 和 WRE 分别核对 Producer、Waiter、Current 及 World Apply。四者可以有不同结果。以下是对现有契约的验收解释，不指定锁、引用计数或新增错误枚举。

| 竞争位置 | 判定与收尾 |
|---|---|
| 同一目标的最后一个 World 等待者退出 | 先核对其余 Waiter、驻留、依赖与预加载需求。仍有需求时不能因该 World 退出而终止共享工作。无需求时由 Manager 按策略继续或取消。无论何种选择，都必须解除对已关闭 World 的访问。 |
| Waiter 取消与结果就绪 | 每个已接纳 Waiter 只有一个获胜的终态。取消先赢则晚到结果不再次交付给它。完成先赢则仍履行必要交付，接收端独立检查写回资格。两种情况都不能提前释放底层仍使用的输入。 |
| 候选发布与停止接纳 | 在 Control Domain 复核发布资格。停止已使发布失去资格时不改 Current，不覆盖新目标的错误。已成立的固定版本交付按原 Waiter 契约收尾。发布先赢也不自动授权 World 写回。 |
| 获取 Snapshot 与关闭 Entry | 与 Entry 关闭同步。先成功取得独立版本的读者可继续读取，关闭先赢则旧 Handle 不再授予新版本。停止新需求与关闭 Entry 是两个观察点，不以一次非同步状态查询裁决竞争。 |
| 释放最后一个 Handle 或 Snapshot | Handle 析构不经已销毁的 Manager。Snapshot 的 Payload 仍依赖的代码、allocator、预算与版本边持续有效，直到相应访问结束。不能要求已停止的 Control Domain 再执行最后一次清理。 |

### 实施前必须验证的寿命问题

若 Payload 要求特定执行域析构，原型须证明该域能覆盖最后一次析构，或由符合亲和性约束的独立释放路径接管。Manager 关闭前排空所有仍访问它的回调。跨 Manager 寿命的版本只保留自身实际依赖。不得让 Manager 等待外部持有者先释放所有 Snapshot，或把最后释放通知投给已经停机的队列。若无法证明，记录受影响的 Payload 和执行域，保持该项未验收。

用旧版本 V1、当前版本 V2 验证。保留 V1 的 Snapshot，驱逐 V2，关闭 Manager，随后从其他线程或 Web 后续回调释放 V1。检查 V2 与 V1 分别在最后使用后归还预算，旧通知不会移除新代依赖边。若存在弱引用，控制块所用 allocator 必须继续有效。对应的双 World、停止和延迟 IO 用例见 [Headless 启动与关闭验收](runtime-lifecycle.md)。
