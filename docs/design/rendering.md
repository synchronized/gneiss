<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 场景提取与多视图呈现

[目标设计](README.md) · [Granit 消费与交接](granit-integration.md) · [分块读取与驻留预算](asset-streaming.md)

从已提交的 World 状态追踪到视图、实际使用的资源版本和提交完成。即使一个窗口停止呈现，其他视图和资源回收仍应继续。

## RND01–08 模块与数据模型

- RND01：通过 Granit 使用 Native Vulkan 或 Emscripten 浏览器 WebGPU，后端由构建目标确定，不建立 RHI；Window/Raw Input 由 Gneiss SDL3 宿主管理；Granit 负责 Surface/Swapchain/Presentation。
- RND02：接入已交接版本的 Granit Render Graph，核对公共接口，不另建编译器、依赖分析或 transient 管理。
- RND03：通用材质、可见性与 Scene 下沉 Granit；Gneiss 管资产驻留及集成。通用 Pipeline 归 Granit，见 GR17。
- RND04：首版串行 Graph、并行 CPU 准备。
- RND05：逻辑 gneiss::rendering 模块，service 由宿主拥有，协调资产绑定、同步及 Granit 服务（GRI01–04）。
- RND06：Granit Retained Render Scene + Immutable Snapshot；不再维护 Gneiss 独立 EnTT 渲染 Registry；接收世界矩阵。
- RND07：每个启用渲染的 Logic World 对应一个 Granit Retained Scene，多 World 可共享 GPU 服务；允许独立渲染代理。
- RND08：World 表达对象，View 表达观察，Target 表达输出，Pipeline 表达算法；一 World 多 View。

## RND09–15 同步

- RND09：增量 Delta + 初始化/恢复 Full Snapshot；结构 Journal 与 Dirty Set 分离。变化交付和积压归属见 [ADR-138](../engineering/decisions/README.md#adr-138-ecs-变化交付与绑定积压)。
- RND10：代理身份为 channel + source entity（含 generation）+ stable local_id；Bridge 在当前通道及同步基线内映射到带有效代次的 Granit Render Object ID；重用必须有明确销毁/创建边界，不能让旧更新命中新代理。Picking 回 Game 验证身份。
- RND11：显式 Extract System + 轻量注册，读取多个组件、生成多个代理；不使用 Meta 自动复制。并行提取使用独立 Writer，稳定合并，禁止冲突写入。
- RND12：EnTT 引用写入不保证 on_update；结构事件可靠记录，Transform/Animation 主动输出变化，其他候选比较有效字段。Dirty 仅优化，不能漏掉直接写入；无可靠标记则扫描比较，不 memcmp 任意对象。
- RND13：Packet 绑定 World 与 Channel，含 epoch、sequence、frame_index、结构命令、组件更新；独立拥有或共享不可变数据，无 Logic 指针/借用 span/帧 Arena。按结构顺序和代理身份应用更新。Epoch 隔离同步时期，Sequence 仅在所属 Epoch 内比较；不与 World Incarnation 或 GPU Device 身份联动。Sequence 耗尽可在合法新 Epoch + Full Sync 边界恢复，禁止静默回绕。
- RND14：已发布 Packet 不可变；队列初始调优值为 2，pending 1 份、16 MiB，容量及大包处理须实测；未发布状态可合并，结构不可静默丢弃。不可恢复的溢出、断序或基线失效触发新 epoch 全量同步；应用前可重试的拒绝不推进 Sequence，已应用后的渲染快照槽满只限制新发布，不重放增量；快照边界之后继续记录增量；快照独立预算，超限施加背压。
- RND15：停止提取、关闭发布、Render 停止新请求、清理代理和需求、确认后释放 Channel；独立数据使 Logic 销毁无需等 GPU，但提取任务必须排空。

```cpp
// 此键仅在已绑定 World 与 Channel 的 Writer 内有效。跨通道映射须携带所属上下文。
struct render_proxy_key { entity_id source; uint32_t local_id; };
class render_delta_writer {
public:
  void create_proxy(render_proxy_key);
  void destroy_proxy(render_proxy_key);
  template<class T> void set(render_proxy_key, T value);
  template<class T> void remove(render_proxy_key);
};
```

## RND16–23 GPU Asset Manager

- RND16：CPU Asset 不含 GPU 句柄；GPU Pull 通过 AssetManager 的 acquire（持续需求）或 load_async（固定 Snapshot）获取 CPU 数据；按执行域契约接纳，上传路径不再借用后释放 Snapshot。Graph transient 归 Granit，History/Target 归 Feature/View，Staging 归上传设施；Manager 仅管资产派生资源。
- RND17：在各 Device 作用域内，Key = Asset GUID + resource type + usage（实际兼容参数，含所需 variant 区分）；版本 = source revision + generation + device epoch。
- RND18：gpu_handle 跟随最新版本并表达需求，无 operator->；gpu_snapshot 固定版本，可复制，绘制使用 snapshot。旧版本在 CPU 权利和 GPU 使用均安全后回收。
- RND19：Gneiss Bridge 持有需求 Handle，Logic 传递资产需求时使用 Asset Ref，已选定版本的输入须固定实际依赖。需求不保证完整驻留，预算压力下可降级或回收全部非 pin 表示；缺失使用 fallback。
- RND20：current 与 candidate 独立；waiting_asset/preparing/queued_upload/uploading/failed；在设备作用域内仅合并目标表示、版本和工作范围兼容的请求，ticket 防过期发布；失败保留仍兼容的旧版本，提交后取消只停止后续工作及发布。
- RND21：上传调优起点为 16 MiB/帧、64 ops、2 ms CPU 录制、64 MiB 在途；4 MiB 暂存页仅为 Granit 候选配置，均非固定契约；共享 Chunk 请求使用 realtime_critical/required_base/visible/prefetch/background，Render 内部上传优先级可独立映射，公平及大任务分块，不可分块时仅允许按策略突破每帧软额度，不突破实际容量。Payload 独立拥有。
- RND22：Granit 负责底层安全销毁；Gneiss 管版本/需求/依赖，上传完成与最后使用完成不同；完成证据的获取方式、Staging 复用及实际保活待核验，不重复造 Fence Manager。
- RND23：类型化 GPU Builder + 显式擦除注册，首版不强制 Meta Capability；CPU prepare 与 Render create/upload 分离，兼容选择明确，签名待 Granit 核验。

## RND24–30 Shader / Material

详见[Shader 与材质目标设计](shader-material.md)和[专项验收](../engineering/checklists/shader-material.md)。

- RND24：Build/Runtime/Demand 依赖分离；GPU Material 固定实际 Shader/Texture 版本，反向依赖触发候选重绑，旧绑定不原地改；同 Texture/View 的安全 mip 增量不必重绑。拒绝强依赖环。
- RND25：Slang 为唯一主力候选，双目标实测通过后才冻结选型。先选 Program，再投影相关离线维度，Cooker 输出 SPIR-V/WGSL 及 reflection、entry point、variant；Runtime 不依赖源语言工具链。只编译实际使用组合，验证后端输出。
- RND26：独立 Shader、Material Template、Material Asset；资产 Template 定义稳定参数 GUID、类型、默认值、显示信息、Pass/状态与逻辑映射，物理布局由目标反射及 Granit 绑定规则导出；Reflection 验证布局而非持久身份。Material 保存覆盖，不多层继承。
- RND27：Runtime Material Instance 独立覆盖，不改资产；数值更新参数、纹理变更重绑、feature/state 选择 variant/pipeline；高频对象值优先 Object Data；Logic 修改经同步。
- RND28：共享 Pipeline Cache，Key 含 shader version/variant/entry points、vertex layout、render state、attachment format/sample count、specialization 等实际兼容项；普通参数/纹理 GUID 不入 Key；Granit 管底层 cache。
- RND29：Frame/View/Material/Object 逻辑 binding scope，不冻结物理 group index；普通绑定基线，bindless 非必需。
- RND30：常驻白/黑/flat normal/error texture、默认/错误材质、sampler、Editor placeholder；匹配采样及 layout 类型；Runtime 缺 Mesh 可跳过；初始化不依赖普通 Asset 加载。

## RND31–37 Pipeline / Graph

- RND31：Pipeline 组合 Feature，Feature 可添加多个 Pass，Granit Graph 负责依赖执行。
- RND32：类型化 Feature + 擦除，initialize/prepare/build/shutdown，Record 为同步 callback；显式 C++ 注册，不做可视化或动态插件首版。
- RND33：Graph Blackboard 按类型共享逻辑资源 ID，单次构建有效，单生产者或显式作用域，不是 Service Locator。
- RND34：build context 直接暴露 Granit graph、blackboard、view、frame、draw lists；只提供常用辅助函数。
- RND35：首版每次渲染任务重建 Graph，后续 profiling 决定拓扑缓存/导入重绑/池化。
- RND36：callback 同步、无 await/阻塞/Logic 修改/跨线程 Recorder；user data 存活至 Graph 销毁；按实际回调边界转换错误并诊断，不预设 C ABI。
- RND37：图内生产消费资源完整声明；间接 Mesh/Texture/Binding、Attachment load/store、上传到绘制状态契约须核验，不擅自插入冲突 barrier。

```cpp
struct shadow_feature {
  result<void> initialize(render_feature_init_context&);
  result<void> prepare(render_prepare_context&);
  result<void> build(render_graph_build_context&);
  void shutdown() noexcept;
};
```

## RND38–44 View / 默认 Pipeline

- RND38：Camera 普通组件，perspective vertical FOV/near/far 或 ortho vertical size/near/far，mask/enabled；World Transform 提供姿态，无 GPU 对象。
- RND39：View Family 可共享准备工作，首版各 View 独立剔除。
- RND40：Window/Texture/Offscreen/External Target，描述借用，Owner 保活；零尺寸/最小化跳过。
- RND41：持久 View Handle 管理 history、previous VP、exposure。cut、resize、投影或管线不兼容、设备代改变和销毁时使相关历史失效。跳帧不推进历史，恢复时重验连续性。
- RND42：Forward PBR 首版，Forward+ 后续，Deferred 可选，不固定 GBuffer 数据模型。
- RND43：Shadow → optional Depth Prepass → Opaque → Sky → Transparent → Post → Tone Mapping → UI/Overlay → Output；按能力/配置启用。
- RND44：Device capabilities、Context/Pipeline settings、View settings 分离；render scale、MSAA、shadow、lighting、post；不支持则降级或报错。

## RND45–49 Visibility / Draw

- RND45：CPU frustum culling，enabled/mask/bounds/distance/LOD/pass；无有效 bounds 保守可见；BVH/occlusion/GPU culling 后续。
- RND46：屏幕误差优先，desired/target/requested/resident LOD 分离，低精度 fallback、迟滞。
- RND47：Draw Item 保存 entity/submesh、帧内 mesh/material/pipeline/object 索引及 sort key；Frame Data 集中保活 snapshots。
- RND48：Opaque pipeline/material 优先兼顾前后深度；Transparent 后向前；Shadow pipeline/mesh；UI 显式顺序；稳定 tie-break；不承诺相交透明正确排序。
- RND49：兼容 mesh/submesh/pipeline/binding/pass/object layout 的普通 instancing；不自动合并任意 Mesh，GPU driven 后续。

## RND50–55 Lighting / Color

- RND50：Directional lux、Point/Spot candela，独立组件，linear color、range、spot inner/outer angle；每 View 限量按贡献和稳定顺序选择，Forward+ 后续。
- RND51：Directional shadow/CSM、Spot、PCF，Atlas 按需；Point/virtual/ray traced 后续；临时图资源或持久 Feature Atlas。
- RND52：Metallic-Roughness PBR，base color、metallic、roughness、normal scale、occlusion、emissive、alpha opaque/mask/blend、cutoff、double sided；五类常见纹理。
- RND53：linear sRGB/Rec.709 primaries，HDR float；base color/emissive 默认 sRGB，normal/metallic/roughness/occlusion/HDR linear；输出 transfer 避免重复 gamma。
- RND54：手动 exposure + filmic tone mapping P0，Bloom/FXAA P1，grading/SSAO P2，TAA/motion blur/DOF P3；不把近似曲线称完整 ACES。
- RND55：Skybox、irradiance、prefiltered environment、BRDF LUT；优先 Cooker 预计算，动态生成是 Render Feature。

## RND56–59 Streaming

- RND56：Base/Chunk/GPU 独立预算；Texture/Mesh Controller 使用 Project 共享 Chunk Service，持续需求与单次请求分离，详见 [Streaming](asset-streaming.md)。
- RND57：普通纹理先准备最粗的 mip。完整分配下，部分上传只减少读取和上传量，不保证节省显存。
  只发布连续且可安全采样的 mip 范围。改变视图或采样器须发布新材质版本。按尺寸重建时计入新旧分配的重叠预算。
  逻辑纹理与 GPU 纹理无需一一对应，后续分页表示遵循[虚拟纹理扩展边界](asset-streaming.md#虚拟纹理扩展边界)。
- RND58：独立 LOD Buffer，低精度先，按最后使用回收；Meshlet/Virtual Geometry 后续。
- RND59：current/candidate/retired/staging/transient/reserved 分别计费，物理 backing 一次；软驻留、硬上传准入，实际值不可得则标估算。

## RND60–63 Frame / Jobs

- RND60：应用同步包后处理已有需求和完成结果，上传与发布分别推进。View 依据固定快照执行可见性、绘制准备及图执行，本次反馈进入后续调度，不等待本次新请求完成。仅在上传完成、状态合法且候选仍有效时发布。无普通帧时继续必要退休与回调。见[场景同步与快照](granit-integration.md)、[驻留与反馈](granit-integration.md)。
- RND61：初始两 GPU frames-in-flight，按 Granit 能力；CPU jobs、Graph callback、GPU 参数、snapshot、staging 分别满足对应释放条件，不在 end_frame 一律 reset。
- RND62：Jobs 并行剔除/LOD/light/draw/sort/CPU skinning/upload prepare；固定不可变 Render Snapshot，Render Executor 单写入，Graph 串行。
- RND63：允许 Game/Render 同物理主线程，逻辑执行域必须分离；独立 Render Thread 须验证 Granit Surface/Device 与宿主线程约束。

## RND64–70 Editor / 跨平台

- RND64：Editor 复用 World/View/Texture Target，Grid/Gizmo/Outline/Picking/Debug/Icon Feature，交互归 Editor。
- RND65：GPU ID picking 异步 readback，帧内 ID table 保活，返回 Game 验证 world/epoch/entity generation/request；不阻塞。
- RND66：Debug Draw line/box/sphere，独立包，单帧/有限时间。
- RND67：能力驱动策略，render_capabilities 表达引擎级功能，不复制底层表。
- RND68：Native Vulkan 与浏览器 WebGPU 共同 Forward、普通绑定、shadow、offscreen、HDR（格式验证）、instancing；compute 按能力；不要求 bindless/async compute/ray tracing。
- RND69：Device Lost 停止旧 epoch 工作，安全清理；CPU 数据保留；首版安全退出，后续重建设备、fallback、需求资源、target/history。
- RND70：可选绘制缺失时使用已就绪且兼容的替代物或跳过；必需输出缺失时按[管线与视图](granit-integration.md)处理受影响执行范围。不能等待 Pipeline 或交付无效数据。图执行失败时已接纳与结果不明的提交仍须安全处理。OOM 按实际容量延期、降级或失败。

## RND71–75 API / 模块 / 路线

```cpp
// 候选签名，仅表达领域服务职责
class service {
public:
  result<void> initialize();
  // World 与 Granit Scene 的绑定及解除由领域服务协调；签名待实施。
  result<void> submit(render_request);
  void tick();
  void request_stop() noexcept;
  bool drained() const noexcept;
  gpu_asset_manager& resources(); // 候选名称，仅访问资产派生表示
  render_statistics statistics() const;
};
```
RND71：submit 为引擎请求而非 GPU submit；显式关闭排空。RND72：Gneiss 聚焦提取、Bridge、资产需求和领域 Feature，目录遵循 GC-A04。物理 Target 待构建核验。RND73：依赖 Granit/Asset/ECS/Math/Async/Jobs/Core/Base，Logic Extract 集成在 Application/Editor 上层，不反向依赖完整 World。RND74：历史 GR01–30 能力按交接版本逐项核验。

### RND73 的绑定与任务边界

在 `bce77679`，[渲染目标](../../engine/src/function/rendering/CMakeLists.txt)公开链接 World。
[服务](../../engine/src/function/rendering/service.cpp)用 World 地址查找场景，在绑定、同步、绘制与反馈时检查停止状态。
[材质](../../engine/src/function/rendering/material_binding.cpp)和[网格](../../engine/src/function/rendering/mesh_upload.cpp)
还通过 World 启动读取和准备任务。同步调用期间地址稳定，但延迟包不能靠地址区分解绑后再次绑定的场景。

[ADR-137](../engineering/decisions/README.md#adr-137-渲染绑定与任务接纳)确定依赖方向。以下是目标调用流程，延迟包和拾取须分别验收。

1. **绑定。** 宿主创建服务。Application 侧检查 World 归属与接纳状态，拒绝重复绑定。
   服务创建场景并返回仅在该服务实例内有效的绑定标识。分配失败不发布映射，代次耗尽拒绝复用。
2. **提交。** Application 侧读取已提交状态，按绑定和通道交付拥有型包。服务按绑定查场景，
   再检查同步 epoch 与序号。完整恢复只更新同步基线，解绑重绑必须换标识。
   视图与拾取沿用同一绑定，回到 Game 域后复核实体和组件身份。
3. **资源任务。** 渲染侧准备拥有输入的任务，由上层在接纳期间经原 World 的 `spawn` 提交，
   将任务句柄交回资源请求。被拒绝时保留未启动任务或显式撤销，不向其他执行域转交。
   延迟包、异步结果和服务场景均不保存 World 借用。
4. **停止。** 上层先关闭该绑定的接纳并撤销发布资格，服务拒绝旧包，已提交工作保活至完成。
   即使没有新帧也推进回收。解绑一个 World 不关闭共享设备，其他绑定仍可提交。

验收时同时检查[目标依赖](../../cmake/testing/architecture.cmake)与[头文件边界](../../cmake/testing/check_isolation.cmake)，
保持无窗口构建独立。用双 World、同一 World 重绑、旧包迟到、任务拒绝和无新帧排空验证。

## 验收与限制

双后端验证；代理重用、队列满、resync、关闭、旧版本/epoch、上传取消、部分提交失败、mip 采样范围、依赖重绑、GPU 预算重叠、resize、picking 过期、shader layout 一致性。底层签名、GPU 完成、实际内存、Slang 工具链未核实；不得把目标 API 当现有实现。资产精确格式留 AF 系列。

## RND76 UI / Text 集成

上层 UI Render Feature 消费拥有型 Draw List，保持绘制序，仅相邻兼容 batch；矩形 scissor，premultiplied alpha，screen UI tone mapping 后。World UI RTT。GPU Glyph Atlas 由 Render 集成持有，固定 page、上传完成发布、最后 GPU 使用后退休，layout 无 UV；Dear ImGui 独立 draw data/atlas。Render Core 不依赖 UI Tree。

## 场景同步、视图与资源释放

本节把 GRI01–16 与 [Granit 快照与背压](granit-integration.md)、[View 与管线](granit-integration.md)、[驻留与反馈](granit-integration.md) 对接。下文的序号和容量场景仅用于验收，不规定新 API、线程或固定的队列大小。

## 一次场景替换如何进入画面

一个启用渲染的 World 对应一个 Granit Retained Scene。同一 World 中的旧场景 A、新场景 B 与独立叠加场景 C 是三个 Scene Instance。只替换 A 时，保留 C。普通替换不要求重建设备、重建整个 Render Scene 或递增同步 Epoch。

1. **从已提交状态提取。** 等待本次需要的结构事务、变换传播和姿态任务完成。按选定活动策略读取对象、灯光、环境、相机及关联资源。准备中的 B 不可见。并行 Writer 只读授权输入，合并后交付拥有型数据。提取完成前不得销毁仍被借用的 World 存储。
2. **保留结构顺序。** 从 A 到 B 的切换可能同时移除代理、创建代理和改变相机。稳定合并时保留销毁和创建的先后关系，只能在同一代理生命周期内合并可覆盖的属性。跟踪必要结构记录，直到变更由可靠的后续存储接管或由有效的全量基线覆盖。普通帧请求被跳过不能清除这批记录。
3. **按一致组合发布。** 若一次逻辑切换需拆成多个传输包，只有形成符合活动策略的完整状态后，才为相关 View 发布新结果。可在接收端暂存候选，或使用完整同步输入。不能把传输分包当作多个业务提交。若容量不足，报告背压或失败，保留仍合法的旧版本。超大全量输入也要检查容量，不能无休止地重试同一个放不下的包。
4. **按快照选择视图输入。** 采用单活动场景方案时，B 的玩法相机和环境只能与包含对应切换的快照组合。新快照未就绪时，可按产品策略使用仍合法的旧组合或跳过，禁止把 B 的玩法相机直接套到仅含 A 的旧场景。Debug Camera Override 可独立指定，但仍需匹配实际 World、View 和目标。有效的叠加场景与其他 World 不跟随此次替换退出。

这里没有规定新旧场景必须在哪一个模拟步切换。若业务允许过渡期共同可见，应明确该组合的对象集合、相机和环境。渲染取已经提交的选择，不在 Bridge 中重新决定游戏逻辑。

## 三种进度分别记录

| 时点 | 负责方与事实 | 不能据此推断 |
|---|---|---|
| 同步应用 | Bridge 跟踪通道、Epoch、已应用 Sequence 和代理映射。Granit 接收结构与属性变更。 | 进入队列不代表已经应用，应用成功也不代表快照已经发布。 |
| 快照发布 | Granit 发布不可变版本。集成层能追溯其覆盖的输入截点和实际 Binding。 | Snapshot Revision 不必与 Sequence 数值相等。资源就绪后即使没有新的结构命令也可能产生新快照。 |
| 视图使用 | 每个 View 独立选择快照、目标代次、历史与有效输出。 | 一个 View 的成功不能证明另一个已消费，更不证明 GPU 完成或用户已看见画面。 |

**容量用例**　已发布快照 S7 覆盖输入 40。Debug 持有 S7，输入 41 已完整应用，但没有新发布槽。此时保持已应用进度 41，S7 仍覆盖 40。容量恢复后从完整状态生成 S8，不能再次执行 41 的创建与销毁。若此时又有 42 已成功应用，允许发布覆盖 42 的完整快照。慢视图不必补画每一帧。

**断序用例**　已应用 40，先收到 42。不得越过缺失的 41 直接执行 42。能可靠补齐时按序恢复。无法补齐或部分应用破坏基线时，停止该基线的普通增量。以 World 的一致截点构建新 Epoch 的完整候选，截点后的变化继续记录。全量安装前失败不得发布半成品，安装后拒绝旧 Epoch 包。快照槽满只限制发布，不能单独成为重放命令的理由。

## 资产与 GPU 的交接

- **需求。** 对允许跟随更新的纹理，可只传资产身份。若提取出的蒙皮数据依赖特定骨架布局或 Mesh 版本，必须固定其实际输入或保留足以验证兼容性的版本信息与拥有数据。换版不兼容时重新准备或跳过该绘制，不把旧 Palette 绑定到新布局。
- **准备和发布。** Gneiss GPU Asset Manager 合并兼容需求、选择表示、核对源版本与设备代。Granit 负责分配、上传、访问状态和完成证据。只有满足可采样范围及绑定兼容性才向新快照发布。正在使用的快照不能在录制中偷偷切换到新 Current。
- **录制和提交。** CPU 结束最后借用后可释放快照。仍未提交的命令由录制路径独立保活，已接纳提交由 Granit 接管。结果不明的提交保守隔离，不能当作确定拒绝后立即回收或重复提交。上传完成只结束相应传输，不能代表后续绘制完成。
- **释放。** Gneiss 停止选择旧表示并撤销相应需求。Granit 核对所有仍在使用的引用、命令与提交。呈现相关资源还要满足独立的呈现释放依据。具体核算见[多视图驻留](asset-streaming.md)。

## 多视图、Preview 与拾取

同一 Play World 的 Game 与 Debug 可共享快照，分别管理相机、目标、可见性、历史与录制。Editor 的本地 Preview World 是另一份投影，不能把 Play 的代理表用作 Preview 的当前对象表。不同进程不共享 GPU 指针或运行时句柄。

异步 Picking 使用发出请求时的 ID 表解码。返回时先核对请求所属的会话、World、View、目标及坐标映射是否仍适用，再核对同步基线、代理创建代、实体代和操作实际依赖的组件身份。即使 Entity 未删除，相同 local_id 的代理也可能已销毁重建。旧命中不得解释为新代理。允许结果延迟时，不能仅因当前帧号不同就丢弃仍有效的命中。远端选择遵循 GC-A07，回写另经授权安全点。过期结果也要释放回读和映射数据。

## 后端与退出

| 配置 | 接入检查 |
|---|---|
| Native Vulkan | 关闭 Debug Window 只停止对应目标的新 Acquire，处理已取得图像和已录制工作，按各自证据退休交换链。最后一代即使不再取得图像也要验证清理路径。缺少相应能力时保留缺测或阻塞结论，不能以固定帧数代替。 |
| Emscripten 浏览器 WebGPU | 可能跨宿主回调的准备放到获取 Canvas 当前纹理之前。无法本轮录制时推迟获取或按策略使用自有离屏资源。尺寸变化或过期后不复用旧资格。停止绘制后仍要推进必要回调，不等待浏览器上屏通知。 |
| 两端共用 | 先停止相关新工作，按依赖排空提取和通道访问，独立处理待提交命令、在途提交及目标释放。设备丢失停止旧设备工作，首版安全退出。故障通知本身不授权释放。 |

后端判定沿用 [呈现与释放](granit-integration.md)及[提交与退休](granit-integration.md)。

## 多视图下的姿态版本

同一 World 的同一提取时点，物理相关的视觉根姿态和去除 Root Motion 的骨骼姿态使用同一插值参数。只在输入、骨架布局和 Mesh 绑定均相容时共享派生结果。低频 View 可消费较早的完整快照，但不得用新根姿态搭配旧 Palette。跳帧、重新绘制或调试相机切换不推进动画时间。见[音频播放与回收](audio.md)。

## UI 绘制包的释放检查

先让一个 Draw List 持有旧字体布局，再切换字体、关闭 Document 和提交新绘制。分别在旧命令尚未提交、已提交但未完成、旧 GPU 使用已结束三个位置尝试复用同一 Atlas 区域。逐一检查 CPU 与录制借用、实际设备使用、上传顺序和资源所有权。不可安全复用时保留旧区域或延迟新上传。版本检查不能替代物理访问隔离。新字体回调不得访问已销毁的树。见[输入分配](input.md)、[文本编辑](text.md)和 [UI 发布](ui.md)。
