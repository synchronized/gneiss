# Gneiss 资产系统架构设计 v0.5

2026-11-25 · 统一设计基线 · API 草案尚未编译验证

本文取代旧版规划中冲突的设计。SDK / Plugin ABI 不在范围内。精确磁盘字段布局、Scene/Prefab Schema 尚未冻结；Meta 集成见第 11.3–11.5 节；Streaming/HTTP 架构已确认，数值参数待性能调优。

## 0. 引擎名称与命名约定

**已确认：** 引擎名称 Gneiss，根命名空间 `gneiss`，所有 CPU 资产类型定义在 `gneiss::asset`，不因所属业务模块或文件目录而改变命名空间。

本版采用上一轮建议的简洁命名作为文档基线：去掉重复的 `asset_` 前缀和 `_asset` 后缀；这属于命名建议，不代表已修改源码。GPU 资源仍属于 `gneiss::render`，运行时 World/GameObject 仍属于 `gneiss`。C++20、LLVM 2 空格、snake_case 保持不变。

```cpp
namespace gneiss::asset {
struct mesh;
struct texture;
struct material;
struct shader;
struct scene;
struct prefab;
struct animation;
struct audio;
} // namespace gneiss::asset

namespace gneiss {
struct mesh_renderer_component {
  asset::ref<asset::mesh> mesh;
  asset::ref<asset::material> material;
};
} // namespace gneiss
```

基础设施统一为 `asset::ref<T>`、`asset::handle<T>`、`asset::snapshot<T>`、`asset::manager`、`asset::client`、`asset::registry`、`asset::database`、`asset::reader`、`asset::storage`、`asset::entry`、`asset::version`、`asset::locator`、`asset::chunk_cache`、`asset::chunk_key`、`asset::dependency_collector`。渲染基础设施建议使用 `render::resource_manager`、`render::resource_handle<T>`、`render::upload_scheduler`；GPU 数据类型仍为 `render::gpu_mesh` 等。

以下代码片段若省略 namespace，按所属模块解释；资产 API 位于 `gneiss::asset`。磁盘字段（如 `asset_id`）、URI `engine://`、持久化 GUID 不随 C++ 命名调整而改变。目录不是命名空间；`asset/types/` 中的类型仍属于 `gneiss::asset`。

## 1. 架构与线程

C++20，LLVM 2 空格，snake_case，模板参数 T。Native 支持 Windows/Linux/macOS/Android/iOS：Game Thread 管理 Logic World 和 CPU AssetManager；Render Thread 管理 Render World、GPU 资源和 RHI；独立 IO Thread 创建并运行 libuv loop（尚未实现），libuv 内部线程池执行文件操作。可选 Decode Executor 负责 CPU 密集任务。Web 使用浏览器 Fetch，Game/Render 为同一物理线程上的逻辑 Executor，解码须分帧或使用 Worker。

```text
Logic World -- RenderDelta --> Render World
    |                              |
AssetManager <--- client --- RenderResourceManager
    |                              |
Registry / Storage / ChunkCache    UploadScheduler / RHI
    |
VFS / libuv / Fetch
```

正式采用 Pull 模型（方案 B），删除 render_asset_bridge 及渲染专用 CPU 需求表。RenderSync 仅同步世界结构和组件值，保持结构变更顺序。Render World 自主管理资源需求。Asset 不依赖 Render。

## 2. Core Async

`task<T>` lazy、move-only、single-consumer；`shared_operation<T>` 多等待者；`completion_state<T>` 一次性结果与恢复通知。`async_runtime` 持有启动任务，支持取消、排空、关闭。普通 ECS update 同步执行，不等待整个协程完成。

```cpp
class executor {
public:
  virtual ~executor() = default;
  virtual bool post(unique_function<void()> job) = 0;
  virtual bool is_current() const noexcept = 0;
};
template <typename F>
auto invoke_on(executor &target, F function);
```

`schedule_on` 切换当前执行上下文；`invoke_on` 在目标 Executor 执行并展开 task<T>，完成后返回调用者 Executor，包括错误路径。Callable、服务及任务帧必须具有独立生命周期。已接受操作的完成通知不可因队列满而丢失；关闭时先拒绝新请求，再排空已接受任务。取消等待者与取消底层操作分离。禁止 IO 回调直接恢复无所有权保护的裸 coroutine_handle。Lazy 成员协程须在普通包装函数中提前复制所需状态，不能延迟访问可能销毁的 this。

## 3. VFS / IO

File-oriented，只读、无共享游标。URI：res://、engine://、cache://、user://（后两者写入暂不实现）。最长前缀匹配，同前缀优先级降序，仅 not_found 回退。拒绝越界路径、处理符号链接逃逸。UTF-8，路径大小写保留。Mount 卸载不使已打开句柄失效。

```cpp
class file_handle {
public:
  bool valid() const noexcept;
  uint64_t size() const noexcept;
  task<io_result<byte_buffer>> read_at_async(
      uint64_t offset, uint64_t size, cancellation_token token = {}) const;
  task<io_result<byte_buffer>> read_all_async(cancellation_token token = {}) const;
  void reset() noexcept;
};
class file_system {
public:
  virtual ~file_system() = default;
  virtual task<io_result<file_handle>> open_async(
      std::string path, cancellation_token token = {}) = 0;
};
class virtual_file_system {
public:
  io_result<mount_id> mount(std::string prefix,
      std::shared_ptr<file_system> backend, mount_options options = {});
  io_result<void> unmount(mount_id id);
  task<io_result<file_handle>> open_async(std::string uri,
      cancellation_token token = {});
};
```

严格范围读取，成功恰好 size 字节，零长度不表示 EOF，检查溢出和分配上限。open 成功后 size 同步可用。句柄及进行中请求共享 file_state。Native libuv_io_context 管理 uv_loop_t、uv_async_t、投递队列、start/request_stop/join；uv_fs_open/fstat/read/close 在 loop 上提交，短读取继续，uv_fs_req_cleanup 覆盖失败路径；取消后仍等待回调。Web 通过已知 Manifest 元数据或探测确定长度，Range 校验 206、Content-Range、长度及版本；小文件允许有界整包回退。详细 IO 实现见附录。

## 4. 身份、Registry、Manifest

资产身份直接复用 gneiss::guid（直接使用 guid，不新增身份包装类型）；新建资产使用 UUID v4，16 字节，文本标准 36 字符，nil 不可作为已登记资产身份，但可表示空引用。内置资产可使用 guid::literal() 固定身份。路径、内容哈希、BuildKey 与身份独立。磁盘 UUID 按标准字节顺序编码，不直接写两个 uint64_t 内存。每个独立子资产拥有 UUID。asset::ref<T>只序列化 ID；类型由 Schema/Registry 验证。

Manifest JSON 是构建根；Registry 二进制为不可变快照；Locator 为 loose_file_locator(uri) 或 package_locator(package_index, entry_index)。索引仅在当前构建有效。Registry 记录 ID、稳定 Type GUID（meta::type::guid()，非运行时 type_id）、Variant、Locator、运行时依赖、内容哈希；表采用连续数组和字符串表。SHA-256 用于内容标识。Web 预加载 Manifest/Registry，Pak 按需 Fetch。

```json
{
  "format_version": 1,
  "build_id": "dev-001",
  "entry_scene": "d37553e3-45c8-4a29-ae26-ada3069d81ec",
  "registry": {"uri": "res://registry.bin", "size": 4096, "sha256": "..."},
  "packages": [{"id": "core", "uri": "res://packages/core.pak", "size": 1048576, "sha256": "..."}]
}
```

哈希及大小为示意。Bootstrap 的物理挂载须先建立，不能依赖尚未加载的 Registry。发布顺序 Pak → Registry → Manifest；内容哈希 URL 不可变，旧构建快照保持可读。整包 SHA-256 不足以验证局部 Range，需可信索引及独立块校验。

## 5. Cooked Asset / Pak

Cooked Asset 是逻辑资产容器：Header、Metadata、Dependency Table、Logical Chunk Table、Payload。Header 字段：magic、container_version、header_size、asset_type、UUID、schema_version、flags、各表 offset/count/size、file_size。Chunk 字段：semantic、semantic_index、offset、stored_size、decoded_size、codec、checksum。Pak 是物理存储：Header、Entry Table、Block Table、资产描述表、逻辑 Chunk 到物理 Block 的映射、可选字符串表、Data Region。Packed 模式允许重排逻辑 Chunk，不要求保留原 .asset 字节；不能将重排后的 Pak Entry 当作原文件的简单子区间。

```cpp
class reader {
public:
  virtual ~reader() = default;
  virtual const descriptor &descriptor() const noexcept = 0;
  virtual task<io_result<byte_buffer>> read_chunk_async(
      uint32_t index, cancellation_token token = {}) = 0;
};
class storage {
public:
  task<io_result<std::shared_ptr<reader>>> open_async(locator locator);
};
```

Reader 返回解压校验后的逻辑 Chunk，Loose/Packed 一致。一个 Variant 不跨 Pak；Bundle 初版对应一个 Pak。None/LZ4/Zstd 独立块压缩，不重复压缩 GPU 编码数据。初始物理块建议 64–256 KiB 小资源聚合、256 KiB–1 MiB 大资源块，非格式限制。Little-endian 固定整数、显式编码、检查范围/重叠/解压上限；容器、Pak、Registry、Manifest、类型 Schema 独立版本，未知必需特性拒绝。精确字段偏移及校验算法待冻结。

平台 Variant 与 AssetId 分离；build_profile 描述平台、图形 API、设备能力。纹理 BC/ASTC/ETC2/RGBA fallback，Shader 后端专用；Runtime 按实际能力选择，不假定所有 WebGPU 设备支持相同格式。

## 6. Editor / Sidecar 元数据

正式选择 Sidecar JSON v1，源文件与 .meta 一起提交 Git。SQLite 为可重建查询索引，CAS 为可重建缓存，不提交。集中式持久元数据方案废弃。

```json
{
  "meta_version": 1,
  "asset_id": "d37553e3-45c8-4a29-ae26-ada3069d81ec",
  "importer": {"id": "gltf", "settings_version": 1},
  "settings": {"generate_tangents": true},
  "sub_assets": [{"key": "mesh/body", "asset_id": "22222222-2222-4222-8222-222222222222", "type": "mesh"}]
}
```

不保存源路径、mtime、Pak Offset、缓存状态。移动源与 meta 保留 UUID；复制新资产分配主/子 UUID，重映射内部引用，外部共享引用保留。复制 meta 导致重复 ID 必须诊断，不静默修复。缺 meta 先确认新资产或恢复身份；缺源保留 meta 并报告 Missing。子资产稳定 key 优先源格式稳定标识，歧义人工确认；removed:true 保留子资产 Tombstone。删除整个源与 meta 的历史由 Git 或显式项目删除记录恢复。JSON 禁止重复 key；全局 UUID 唯一；未知版本拒绝；临时文件原子替换，多文件操作需恢复日志。

AssetDatabase API：scan、register_asset、move_asset、duplicate_asset、remove_asset（正式实现拆分删除/注销）、reimport、find、find_by_path、get_dependents、diagnostics。返回记录的生命周期须明确，建议值或不可变快照。

## 7. Importer / Compiler / Cooker

Importer 解析源文件，产生类型专用平台无关 IR 和源依赖；Compiler 同步 CPU 任务生成 compiled_asset（ID/type/schema/chunks/dependencies），由 Build Executor 执行；Cooker 调度依赖图、缓存、验证、Pak/Registry/Manifest。Editor 与 CLI 共享核心逻辑，不要求共享进程或连接。

```cpp
class importer {
public:
  virtual ~importer() = default;
  virtual std::string_view id() const noexcept = 0;
  virtual uint32_t version() const noexcept = 0;
  virtual task<result<import_result>> import_async(import_request request) = 0;
};
class compiler {
public:
  virtual ~compiler() = default;
  virtual guid supported_type() const noexcept = 0;
  virtual result<compiled_asset> compile(const compile_request &request) = 0;
};
```

BuildKey = SHA-256(规范编码的源哈希、设置、Importer/Compiler/工具链版本、目标 Profile、构建依赖哈希、影响输出的身份及其他输入)。CAS 对象不可变，BuildKey 映射输出哈希。第一版 Compile Cache 优先，IR 磁盘缓存延后。Source/Build/Runtime 依赖分离，非法构建环拒绝。先发现依赖再计算最终缓存键；动态发现依赖时重新验证。构建失败不发布半成品。

## 8. AssetManager 生命周期

asset::ref<T> 持久弱身份；asset::handle<T> 可复制、强驻留、跟随最新版本；asset::snapshot<T> 固定不可变版本、跨线程读取。强 Handle 保护已发布基础数据，流式 Chunk 独立。普通资产基础数据即完整数据。Manager 持有 Entry 与缓存，独立 strong_handle_count/pin_count，不能用 shared_ptr use_count 代替。版本控制块统计 retired bytes。

```cpp
class manager {
public:
  template <typename T> handle<T> request(guid id);
  template <typename T> asset_result<handle<T>> try_request(guid id);
  template <typename T> task<asset_result<handle<T>>> load_async(
      guid id, cancellation_token token = {});
  template <typename T> snapshot<T> acquire(guid id) const;
  status_info status(guid id) const;
  void request_reload(guid id);
  void set_cpu_budget(uint64_t bytes);
  memory_statistics memory_stats() const;
  void collect_garbage();
  void dispatch_events();
  void request_shutdown();
  task<void> shutdown_async();
};
```

request 立即启动或复用加载，load_async 为 Lazy Task，等待成功发布；首次错误可查询，重试需显式策略。Entry 包含 id/type/current/operation/target_revision/published_generation/last_error/strong_handle_count/last_access_tick。加载状态 idle/queued/loading/failed 与 current 是否存在独立。Game Executor 唯一写入；跨线程 current 读取与驻留计数/驱逐必须同步，不能仅凭一次原子计数检查保证安全。可将新驻留获取限定在 Game Executor。Snapshot 可独立于 Manager 存活。

Single-flight Key = ID + Variant + Registry Revision（强制重试或重载另有 attempt serial）。Manager 拥有操作，等待者取消不影响其他请求。Load Ticket 固定目标，过期结果不得发布。热重载成功才切换，失败保留旧版本；content_revision、published_generation、load_revision 分离。版本标识不能因 Entry 重建而碰撞。

Runtime 依赖 required/preload/reference；required 等待图无环，preload 不阻塞发布，reference 延迟请求。retained 为独立生命周期属性，禁止强引用环；需要固定依赖版本时持有 Snapshot，而非跟随版本 Handle。CPU Ready 不包含 GPU Ready。LRU 仅驱逐无 Handle/Pin 的缓存；RAII pin；软预算统计 current、evictable、pinned、retired、loading，分类重叠不能重复求和。预算压力不得破坏强驻留。

## 9. AssetClient 与 Pull 渲染模型

```cpp
class client {
public:
  template <typename T> task<asset_result<snapshot<T>>> load_async(
      guid id, request_options options = {});
  template <typename T> task<asset_result<chunk_snapshot>> load_chunk_async(
      snapshot<T> asset, uint32_t index, request_options options = {});
};
```

通过 invoke_on(game_executor, callable) 调用 Manager，临时强 Handle 获取 Snapshot 后释放，结果恢复到调用者 Executor。Client 不缓存、不维护渲染需求。服务状态共享所有权；取消仅移除对应 waiter。优先级须传递至实际加载调度。资产失效通知包含 content_revision，即使 CPU 已驱逐也发送；初版全局变更队列过滤，后续 RAII subscription。通知不可静默丢失，可合并为最新版本并提供重新同步。

RenderSync 仅传 AssetRef、组件值和结构 Delta。Render World 持有 GPU Handle；GPU Manager 主动请求 CPU Snapshot、展开 Material Shader/Texture 依赖、提交上传。CPU Snapshot 仅保留到源数据不再使用，不永久持有 CPU Handle。GPU Handle 跟随最新成功版本，固定 GPU Version 用于帧内引用。

```cpp
struct render_resource_key {
  guid id;
  guid type;
  uint32_t usage_variant;
};
struct render_resource_version_key {
  render_resource_key resource;
  uint64_t asset_generation;
  uint64_t device_epoch;
};
class resource_manager {
public:
  template <typename T> resource_handle<T> request(render_resource_key key);
  void pump();
  void collect_garbage();
  void set_gpu_budget(uint64_t bytes);
};
```

GPU Entry 持有 current/pending、需求计数、目标版本、操作序号。GPU Single-flight 按版本；新版本成功后在帧边界切换，失败保留旧版本。Material 旧 GPU 版本持有实际依赖 GPU 版本，避免绑定提前释放。设备重建增加 epoch。GPU 缓存独立 LRU，实际销毁由 Render Thread 延迟处理。

## 10. GPU Upload Scheduler

Builder 创建目标资源并生成通用 Upload Plan；Scheduler 不理解资产类型。buffer_upload/texture_upload 持有目标资源生命周期与 shared_byte_buffer，不能只保存裸 span。创建、录制、提交、完成、发布分离。

```cpp
struct upload_budget {
  uint64_t max_bytes_per_frame = 16ull * 1024 * 1024;
  uint32_t max_operations_per_frame = 64;
  uint32_t max_cpu_time_us = 2000;
  uint64_t max_in_flight_bytes = 64ull * 1024 * 1024;
};
class upload_scheduler {
public:
  result<upload_id> enqueue(upload_request request);
  task<result<upload_result>> submit_async(upload_request request);
  void cancel(upload_id id);
  void set_priority(upload_id id, upload_priority priority);
  void set_budget(upload_budget budget);
  void pump();
  void poll_completions();
};
struct completion_token {
  uint64_t device_epoch;
  uint32_t queue_id;
  uint64_t submission_id;
};
```

预算为初始调优值；优先级 critical/high/normal/background，支持大任务拆分及公平调度。Staging Page Pool + Linear Allocation，初始 4 MiB Page，Move-only 分配凭证，提交后按 completion_token 回收。Native 与 WebGPU 后端分别实现合法映射/writeBuffer/writeTexture/copy。第一版单 Graphics Queue，完成且状态转换正确才发布 Ready。GPU Retirement Queue 等待最后一次使用（不是仅上传完成），多队列未来需覆盖全部使用条件。取消已提交工作只能停止后续提交/发布，仍须安全回收。设备丢失需终止旧 epoch 操作并由后端安全释放。

## 11. Streaming Residency

三层独立：Asset Metadata/Base、CPU Chunk、GPU Residency。普通资产完整加载；流式 asset::texture / asset::mesh 保存描述、Mip/LOD 索引而非全部字节。强 Handle 保护完整描述及规定基础数据。Chunk Snapshot 独立持有不可变字节；span 生命周期不超过 Snapshot。

```cpp
struct chunk_key {
  guid id;
  variant_key variant;
  uint64_t content_revision;
  uint32_t chunk_index;
};
class chunk_snapshot {
public:
  explicit operator bool() const noexcept;
  chunk_key key() const noexcept;
  std::span<const std::byte> bytes() const noexcept;
  uint64_t size() const noexcept;
};
```

AssetChunkCache 负责逻辑 Chunk 的 Single-flight、LRU、预算、取消；Pak Block 初版仅短期共享读取，不长期双重缓存。Snapshot 绑定不可变存储版本，旧版本不可访问时返回 version_unavailable，不读取新版本冒充旧数据。

Texture Streaming 先加载 Mip Tail，再提高精度；desired_first_mip/requested_first_mip/resident_first_mip 分离。初版完整 GPU Texture + 部分 Mip 上传，通过 View/Sampler 限制未初始化级别，不承诺显存节省；进阶动态缩小/扩大 GPU Texture，成功后切换，考虑双份显存和旧 Mip 复制。Sparse/Virtual Texture 暂不考虑。Mesh LOD 独立 Vertex/Index Buffer，低精度优先，按最后使用 Fence 回收。GPU 强 Handle 对流式资源保护可用基础表示，不保证所有高精度级别驻留；该细化需在 Streaming API 冻结时明确。

策略分散：render/texture_streaming_manager、mesh_streaming_manager；audio/scene 各自管理业务需求；AssetManager 不感知相机。具体调度与背压见 11.1，HTTP Range 见 11.2。

## 11.1 Streaming Scheduler（已确认架构）

采用分布式业务需求决策、分层调度、统一优先级协议和背压，不引入全局业务 ResourceScheduler。Texture/Mesh 策略位于 Render Executor，Audio/Scene 各自决定需求。AssetManager、Chunk Cache、IO、Decode、Upload 各自管理容量和吞吐。

```cpp
enum class priority : uint8_t {
  background, low, normal, high, critical
};
struct request_options {
  asset::priority priority = asset::priority::normal;
  float importance = 1.0f;
  async::cancellation_token cancellation;
};
struct texture_streaming_state {
  uint32_t desired_first_mip;
  uint32_t target_first_mip;
  uint32_t requested_first_mip;
  uint32_t resident_first_mip;
};
```

Desired 是画质需求，Target 是预算允许的目标，Requested 是已提交目标，Resident 是实际可安全使用的连续 Mip 范围。未驻留用 optional 或明确 sentinel 表示；Mesh 使用独立 LOD 集合。多对象共享纹理时聚合最高有效精度需求。Mip 初步估算 floor(log2(texture_size / projected_size))，限制合法范围，考虑 UV 密度、重复、视角和 bias；Mesh 使用屏幕空间几何误差。每帧提交需求而非重新发起 IO。共享操作采用有效等待者最高优先级，取消后重新计算；同级 importance 需有限且非负，增加 aging 防止饥饿。

迟滞：以归一化精度需求为基准，升级阈值 1.2、降级 0.8，升级延迟 3 帧、降级 120 帧仅为初始调参值；压力下可加速降级但保留基础表示。实际策略可使用时间而非帧数以适配不同帧率。

```cpp
struct streaming_policy {
  float upgrade_threshold = 1.2f;
  float downgrade_threshold = 0.8f;
  uint32_t upgrade_delay_frames = 3;
  uint32_t downgrade_delay_frames = 120;
};
class texture_streaming_manager {
public:
  void begin_frame();
  void submit_demand(render_resource_key key,
                     float projected_texels, float importance);
  void end_frame();
  void pump();
  void set_policy(streaming_policy policy);
  streaming_stats stats() const;
};
```

预算区分 Cache（驻留）、In-flight（临时占用）、Throughput（每帧处理量）。IO/Decode/Upload 各设 pending bytes 和并发上限。下游容量不足时暂停新低优先级请求。采用非阻塞 RAII reservation；不得持有资源循环等待另一预算，失败时回滚或延迟；物理内存按实际所有权计费，避免共享 slice 重复计费或提前释放。硬容量限制与强驻留软预算分别处理。

```cpp
class resource_budget {
public:
  explicit resource_budget(uint64_t capacity);
  std::optional<budget_reservation> try_reserve(uint64_t bytes);
  void set_capacity(uint64_t bytes);
  uint64_t used() const noexcept;
  uint64_t available() const noexcept;
};
```

reservation 为 move-only，析构归还预算，控制块寿命覆盖 reservation；缩减容量不撤销既有 reservation。跨线程使用需同步。GPU 方案 A 只节省 IO/CPU/上传量，不保证显存节省；方案 B 需要预留新旧 GPU 对象重叠预算。验收：需求抖动、共享优先级提升、下游阻塞、预算缩减、取消释放、热重载及设备重建。

## 11.2 HTTP Range Scheduler（已确认架构）

位于通用 IO/HTTP FileSystem 内部，不依赖 AssetId 或 Pak 语义。Web 使用 Fetch；Native 初版仅 libuv 本地 IO，未来可接 libcurl。HTTP Transport 负责实际 HTTP/TLS/响应体限制，Scheduler 负责调度。已知 Manifest 文件大小与版本时无需 HEAD。发布 Pak 使用内容哈希 URL，强 ETag 可作为版本标识的替代；无可靠版本的可变 URL 不用于长期随机读取。缓存键包含 URL、版本及必要的请求身份隔离。

```cpp
struct byte_range { uint64_t offset; uint64_t size; };
struct http_file_desc {
  std::string url;
  uint64_t size = 0;
  std::optional<content_hash> hash;
  std::optional<std::string> etag;
};
struct range_merge_policy {
  uint64_t max_gap_bytes = 32ull * 1024;
  uint64_t max_merged_bytes = 2ull * 1024 * 1024;
  float max_read_amplification = 1.25f;
  uint32_t merge_window_us = 2000;
};
struct http_scheduler_config {
  uint32_t max_in_flight_requests = 6;
  uint32_t max_requests_per_origin = 4;
  uint64_t max_in_flight_bytes = 16ull * 1024 * 1024;
  uint64_t max_queued_bytes = 64ull * 1024 * 1024;
  range_merge_policy merge;
};
```

以上数值是初始配置，不是浏览器限制。内部半开区间，HTTP 结束位置包含式；检查溢出、文件边界，零长度不发网络请求。IO priority 独立于 Asset priority，由 Storage 映射。

逻辑 waiter 与物理 operation 分离：完全相同请求共享；已提交的包含区间共享结果；尚未提交的重叠/相邻区间可合并。读取放大率 = 合并区间长度 / 请求区间并集长度。合并受最大间隔、响应大小、放大率、延迟约束；critical 可跳过等待窗口。部分重叠已提交请求初版可独立读取，不强制复杂拼接。已提交低优先级默认不抢占，预留高优先级容量并 aging。所有 waiter 取消才尝试 abort，底层完成仍须安全处理。

```cpp
class http_transport {
public:
  virtual ~http_transport() = default;
  virtual async::task<io_result<http_response>>
  execute_async(http_request request) = 0;
};
class http_range_scheduler {
public:
  async::task<io_result<shared_byte_buffer>>
  read_async(http_range_request request);
  void set_config(http_scheduler_config config);
  void pump();
  http_scheduler_stats stats() const;
  void request_shutdown();
  async::task<void> shutdown_async();
};
```

shared_byte_buffer 持有不可变 backing storage 和 offset/size，slice 校验边界；小 slice 长期保留大响应时可复制。响应内存预算随 backing storage 生命周期转移，不能在 Fetch 回调结束时提前归还；网络并发额度与内存额度分离。

| 响应 | 规则 |
|---|---|
| 206 | 严格验证 Content-Range、总长度、实际长度、版本 |
| 200 | 仅允许有界整文件回退（初始 8 MiB），验证长度/版本/哈希后切片 |
| 404 | not_found |
| 416 | 检查范围和版本，不盲目重试 |
| 429/5xx/临时网络错误 | 有限重试、退避，遵守 Retry-After 与取消 |
| 版本不匹配 | version_mismatch，禁止混用版本 |

Transport 必须在读取响应体过程中限制大小，不能只在完整下载后检查。CDN 应支持 Range、CORS 暴露必要响应头，Pak 禁止透明内容编码改变字节偏移；整包 SHA256 不能单独验证部分读取，逻辑/物理块校验及可信索引另行规定。浏览器 HTTP Cache 可利用但不假设 206 自动缓存或合并；初版内存 Chunk Cache + 短期共享 Range，IndexedDB/OPFS 后续。Asset Chunk、Pak Block、HTTP Range 粒度独立，Cooker 可优化相邻访问布局。

Native 未来 HTTP 在 IO Executor；Web 在主线程逻辑 IO 阶段，完成回调投递到目标 Executor，不直接修改 AssetManager。关闭时停止接收、取消、排空回调后销毁。验收包括重叠/包含、队列满、取消共享 waiter、错误 206、超限 200、版本切换、CORS、短响应、重试及关闭。

## 11.3 Meta、Representation 与资产引用

### 已有基础设施（用户提供）

Gneiss Meta 更接近 EnTT Meta / RTTR 风格，而非 Godot Object/ClassDB。普通 C++ 类型可参与反射，不要求继承 object。注册使用 `meta::registration::type<T>()`、显式 `property_id`、属性扩展 Policy；`.commit()` 只提交当前内容，`meta::registry` 最终统一冻结。`meta::type` 持有 registry_ref；有效原生类型不一定已注册，`registered()` 与 `operator bool()` 不等价。`extension<T>()` 返回借用的冻结元数据，必须保活 type 视图。

```cpp
meta::registration::type<camera_description>()
    .property<&camera_description::settings>(
        gneiss::property_id{1}, "settings")
    (serialization::field_policy{.required = true})
    .property<&camera_description::is_primary>(
        gneiss::property_id{4}, "is_primary")
    (serialization::field_policy{.required = true})
    .commit();
```

| 机制 | 职责 |
|---|---|
| value_traits<T> | 整体属性值传递与写回 |
| representation_traits<T> / representation_ops | 固定原生表示转换，不改变对象/标量分类 |
| Capability | 类型结构与类型擦除操作 |
| Type Extension | 业务静态定义及不可变 Ops |
| Property Policy | 字段业务约束 |

不新增 property_info、集中 property_flags、独立 Serialization Codec Registry，也不在 meta::value 内加入 AssetRef 特殊分支。Meta 核心不依赖 Asset、Scene、Editor 或 Archive。

### GUID 与 Representation

现有 guid 使用 `std::array<std::uint8_t, 16>`，提供 generate、nil、from_bytes、parse、literal、bytes、is_nil、string 及按字节比较。随机源异常由业务边界转换为 error。现有 representation 如下：

```cpp
template <> struct representation_traits<guid> {
  static constexpr bool enabled = true;
  using representation_type = std::optional<std::string>;
  static representation_type encode(const guid &input) {
    return input ? representation_type{input.string()}
                 : representation_type{};
  }
  static result<guid> decode(const representation_type &input) {
    if (!input)
      return guid{};
    auto id = guid::parse(*input);
    if (!id || id->string() != *input)
      return error::invalid_argument;
    return *id;
  }
};
```

现有 decode 接受规范全零字符串，encode 则输出 null；是否拒绝全零字符串尚未决定，不擅自修改。资产引用建议使用 `asset::ref<T> -> guid -> optional<string>` 表示链。递归表示转换及循环检测是建议契约，尚未确认现有实现支持。解码只恢复值，不查询资产或加载资源。

通用 JSON 序列化输出 UUID 字符串或 null；通用 Binary Metadata 按同一 Representation 编码 Optional/String。Registry、Pak、Cooked Header、Dependency Table 等专用协议直接编码 guid.bytes() 的固定 16 字节，不经过通用反射序列化。Archive 不隐式覆盖固定 Representation。大型 Payload 继续使用专用 Chunk。

### Asset Reference Capability

Capability 负责引用业务语义，Representation 负责持久化表示，两者不可替代。最小操作为 target_type、get、set；不提供 exists、load、resolve、GPU 状态等服务操作。Nil GUID 可通过 set 清空。

```cpp
namespace gneiss::asset::cap {
struct reference_ops;
struct reference {
  using ops_type = reference_ops;
};
struct reference_ops {
  // 目标类型身份须在所属 Meta Registry 中解析。
  gneiss::type_id (*target_type_id)();
  result<guid> (*get)(const void *);
  result<void> (*set)(void *, guid);
};
template <bool Const> class reference_view;
template <class T> struct reference_traits {
  static constexpr bool enabled = false;
};
template <class T> struct reference_traits<asset::ref<T>> {
  static constexpr bool enabled = true;
  using value_type = asset::ref<T>;
  using asset_type = T;
  static guid get(const value_type &value) { return value.id(); }
  static result<void> set(value_type &value, guid id) {
    value.set_id(id);
    return {};
  }
};
} // namespace gneiss::asset::cap
```

以上为资产侧需求示意，不替代另一会话的 Capability 最终规范。原提案的 target_type() 可通过 registry 上下文参数或由 Facade 解析原生 type_id 实现，不能无条件使用全局 Registry。Model 的 get lambda 必须显式返回 result<guid>，避免函数指针返回类型不匹配；所有必需 Ops 必须初始化。View 负责类型、const、空值及借用生命周期约束；底层 void* Ops 只接受已验证对象。属性 getter 可能返回副本，修改 View 后是否需要 property.set 写回由现有 value_traits/属性契约决定。

模板实例应由 Traits/Provider 自动生成能力，不逐个手动注册。C++20 不能枚举任意模板偏特化，发现机制需显式能力列表或最终 Capability Contract 所规定的机制。当前已知 `meta::type::capability<C>()` 返回 `C::facade_type{*this}`，受 `cap::contract` 约束；不再另行定义平行的 Capability 框架。另一会话完整规范未在本次核对。

### 序列化与依赖收集边界

Serializer 先应用字段 Policy，再处理固定 Representation（如支持递归则检测环），否则按原生 Capability 遍历。反序列化先构造合法原生值，再通过属性访问协议写入。Asset Handle、Snapshot、GPU Handle 不持久化。字段 required、引用非空、资产存在、Required 加载依赖是不同约束。

Cooker/Editor 应遍历原生 Meta Object Graph，识别 asset::cap::reference，不扫描序列化后的 UUID 字符串。可通过 asset::dependency_policy 表达 reference/preload/required 与 retained 生命周期属性；具体 Policy、容器传播、重复引用合并及非反射依赖入口待讨论。缺失资产在 Editor 应保留原始引用并诊断；Cooker 按构建规则验证。Prefab Override 推荐稳定 PropertyId 路径，Representation 类型默认整体覆盖；容器路径、对象引用与迁移尚未冻结。

## 11.4 统一类型身份与 Meta Extension

### 已确认的类型身份

| 身份 | 来源 | 持久化 |
|---|---|---|
| Runtime TypeId | gneiss::type_id，运行时分配 | 否 |
| Type GUID | T::type_guid 或 type_identity<T>::guid() | 是 |
| Asset / GameObject GUID | guid::generate() 或固定 literal | 是 |
| PropertyId | 显式 gneiss::property_id | 是 |
| Meta Schema Version | meta::type::schema_version() | 是 |

注册类型提供稳定 GUID；自动生成的原生模板类型不必为每个实例分配持久化 GUID。资产持久化类型身份直接使用 meta::type::guid()，不另设 asset_type_traits 或另一套 Asset Type GUID。GUID 相同不等于 C++ 指针可安全转换；原生类型检查仍必需。

### 唯一静态定义来源

取消独立 Asset Type Registry 的注册和 Descriptor 所有权。meta::registry 统一存储类型定义，各模块通过 Type Extension 提交静态信息。具体资产的 asset::registry（GUID、Locator、依赖、Variant）独立保留；Importer Registry 仍独立，因为按源格式、ImporterId、内容等选择，可能输出多种资产。Compiler 和 GPU Builder 的静态定义可存入 Extension，运行时选择与服务状态仍由各业务模块负责。

```cpp
namespace gneiss::asset {
enum class residency_mode : uint8_t { complete, streamable };
struct type_extension {
  const loader_ops *loader = nullptr;
  uint32_t cooked_schema_version = 1;
  residency_mode residency = residency_mode::complete;
};
} // namespace gneiss::asset
```

此结构为建议 API。Meta Schema 描述反射字段，Cooked Schema 描述专用 Metadata/Payload/Chunk 语义，独立版本；容器版本又独立。运行时可加载资产须具有非 nil Type GUID、已注册类型和合法 Loader。静态 Ops 不持有服务实例，运行时依赖通过 Context 注入。

```cpp
// 注册语法示意，沿用实际 Extension 注册 API。
meta::registration::type<texture>()
    .extension(asset::type_extension{
        .loader = &asset::loader_model<texture, texture_loader>::ops,
        .cooked_schema_version = 1,
        .residency = asset::residency_mode::streamable})
    .commit();
```

各模块先 commit，再统一 freeze。Meta 验证通用冲突；Asset/Cooker/Render 在冻结后验证各自 Extension 并建立必要的派生索引，再启动服务。Runtime 不注册或链接 Editor/Cooker 专用 Ops；静态定义在使用期间不得卸载，热重载仅更新资产内容。Compiler 多实现组织（Compiler Type Extension 或 Asset Type 上的列表）、GPU Builder 多实现选择尚未冻结。

### 运行时类型解析

假设 Meta Registry 提供 GUID 查找；若尚无此接口，应补充而非重复注册类型。二进制 Asset Registry 的 Type Table 保存 16 字节 Type GUID，Asset Record 保存 uint32_t type_index。读取构建快照时可预解析为：

```cpp
struct resolved_asset_type {
  meta::type type;
  const asset::type_extension *extension;
};
```

检查 registered()、GUID、Extension、Loader 与支持的 Cooked Schema。未知类型或不兼容 Schema 返回明确错误。异步操作持有 meta::type 或包含它的不可变 Registry Snapshot，不只保存裸 Extension 指针。跨 Registry 使用 GUID 比较持久化身份；同 Registry 用 type 相等比较；原生数据转换检查实际运行时类型。第一版精确类型匹配是推荐，尚未由用户确认；不实现仅凭 GUID 的多态指针转换。

## 11.5 Loader 与资产构建扩展

AssetManager 负责身份、Registry、Variant、Single-flight、依赖、发布、驻留。AssetStorage 根据 Locator 提供 Reader。Loader 只负责 Cooked 数据到 CPU Asset 的转换，不自行查找路径或随意递归加载资产。以下为未编译的 API 草案：

```cpp
struct load_context {
  guid id;
  uint64_t content_revision;
  variant_key variant;
  std::shared_ptr<asset::reader> reader;
  dependency_view dependencies;
  request_options options;
};
struct loaded_asset {
  meta::type type;
  std::shared_ptr<const void> data;
  uint64_t resident_bytes;
};
struct loader_ops {
  async::task<result<loaded_asset>> (*load_async)(load_context);
};
```

`loader_model<T, Loader>` 生成不可变 Ops，调用 `Loader::load_async(load_context)`，检查结果并构造拥有真实 T 的不可变数据，记录实际原生类型及内存占用。不能以 sizeof(T) 代替堆内存统计；Loader 或类型提供统计规则，避免重复计算共享数据。Context 按值持有 Reader 和依赖版本租约，异步操作持有服务及 Meta 生命周期。普通结构化资产可使用 reflected_loader<T>；Mesh/Texture/Audio 使用专用 Loader，Metadata 仍可通过反射读取。Loader 不接触 RHI。

Required Dependency 若为解码所需，必须在该解码阶段之前准备完成（修正此前统一在解码之后处理的草案）。AssetManager 维护等待图并检测环，通过 dependency_view 传入已准备的 Snapshot；reference/preload 不阻塞基础数据发布。需要保留精确依赖版本时保存 Snapshot，而非仅保存跟随最新版本的 Handle；禁止 retained 强引用环。Loader 不绕开统一依赖调度。

GPU Builder 静态定义可作为 render::resource_extension；同一 CPU 类型可生成多个 GPU Resource 类型，选择依据包含 Resource Type、Usage Variant 及设备能力。RenderResourceManager 继续通过 AssetClient 主动请求，不引入 Bridge。Compiler 静态定义与 Loader 分离，Importer/Compiler/Cooker 的原有构建职责及 CAS 规则保持不变。

### 新增验收要求

- 跨进程、平台、注册顺序变化后 Type GUID 保持稳定，Runtime TypeId 不写盘。
- 多模块 commit 后统一 freeze；重复 Extension、类型 GUID 冲突诊断；业务验证不侵入 Meta。
- 未注册原生类型不能作为持久化资产类型；错误 Loader/Schema 被拒绝。
- GUID nil、规范文本、非法输入、Representation 链与属性写回测试；专用协议 UUID 固定 16 字节。
- Asset Reference Facade 使用所属 Registry；const、空 View、临时属性值及类型不匹配测试。
- Required 依赖先于必要解码阶段，循环不死锁；异步加载持有 Meta 和 Reader 生命周期。

## 12. 模块目录

```text
gneiss/
  core/async/       task, executor, async_runtime, completion_state, shared_operation, cancellation, invoke_on
  io/core/          file_handle, file_state, file_system, io_error
  io/vfs/           virtual_file_system, mount_table, uri
  io/native/        libuv_io_context, native_file_system, native_file_state
  core/memory/     resource_budget, budget_reservation, shared_byte_buffer
  io/web/           web_fetch_file_system, web_fetch_file_state
  io/http/          http_transport, http_range_scheduler, http_file_state, range_merge_policy, backend/web_fetch_transport
  io/memory/        memory_file_system
  asset/types/      mesh, texture, material, shader, scene, prefab, animation, audio
  asset/dependency/ dependency_collector (待设计)
  asset/core/        ref, handle, snapshot, chunk_key
  asset/cap/        reference (复用 Meta Capability Contract)
  asset/type/       type_extension, loader_ops, loader_model, validate_types
  serialization/    field_policy, serializer, deserializer, archive/, schema_migration
  asset/registry/   registry, registry_reader, registry_format
  asset/manifest/   build_manifest, manifest_reader
  asset/storage/    storage, reader, loose_asset_reader, package_asset_reader
  asset/package/    pak_format, pak_reader, package_manager
  asset/runtime/    manager, entry, version, load_operation, loader
  asset/client/     client, request_options, change_event
  asset/residency/  residency_manager, pin
  asset/streaming/  chunk_cache, chunk_snapshot, chunk_load_operation
  render/sync/      render_sync, render_delta, render_change_journal
  render/resource/  resource_manager, resource_handle, gpu_resource_version, builder/
  render/upload/    upload_scheduler, staging_allocator, gpu_retirement_queue
  render/streaming/ texture_streaming_manager, mesh_streaming_manager
  rhi/              device, queue, command_encoder, completion_token, backend/
  editor/asset/     database, sidecar_meta_store, scanner, sub_asset_reconciler
  tools/asset_pipeline/ importer_registry, compiler_extension, import/, compile/, build/, package/
  render/           resource_extension (静态 Builder 定义)
  tests/
```

各名称对应 .hpp/.cpp（模板通常在头文件）。不再存在 render/bridge/。

## 13. 开发路线与验收

| 版本 | 范围 | 验收 |
|---|---|---|
| V0.1 | Core Async、libuv、VFS、Fetch | 非阻塞帧、取消、短读、Mount 卸载、安全关闭 |
| V0.2 | UUID、Sidecar、Registry、CPU Manager、Loose Reader | 重复 ID 诊断、Meta Extension/Type GUID、Loader、Single-flight、强驻留、依赖环、热重载 |
| V0.3 | Cooker、CAS、Pak、Manifest、Variant | Loose/Packed 等价、Range 校验、增量构建、原子发布 |
| V0.4 | AssetClient、RenderDelta、GPU Manager、Upload | Pull 请求、上传预算、Fence、设备重建、CPU/GPU 独立 |
| V0.5 | Chunk Cache、Mip/LOD Streaming、Editor 完善 | 部分加载、迟滞、Range 合并、背压、旧版本一致性、Git 协作 |
| V1.0 | 格式兼容、诊断、性能、CI | 跨平台回归、模糊测试、无悬空回调、发布文档 |

关闭顺序：停止世界新需求 → 取消 GPU/CPU 加载及跨 Executor 请求 → 保持 Executor 和 IO loop 运转直至完成通知排空 → 停止发布 → GPU 工作安全完成或设备丢失处理 → 释放缓存和文件 → 关闭 libuv loop 并 join → 关闭 Runtime。Web 关闭以异步阶段推进，不阻塞浏览器。

重点测试：三个 waiter 仅一次 IO/Decode；单 waiter 取消；乱序热重载；旧 Snapshot 存活；Required/Retained 环；队列满；强驻留超预算；GPU 上传取消；旧 epoch 回调；恶意 offset/count/解压长度；Range 返回 200/错误版本；Git 重命名和复制冲突。

## 14. 尚未冻结的议题

1. 下一步：asset::dependency_collector，原生 Meta 遍历、容器/Optional、Policy、重复引用、非反射依赖与验证。
2. Scene/Prefab/Material 序列化、对象引用恢复、两阶段实例化、Override 路径、Schema migration；Representation 递归契约及精确类型匹配待确认。
   Compiler 多实现组织、GPU Builder 选择及最终 Capability Contract 对接待确认；不再设计独立 Asset Type Registry。
3. 错误处理、重试、占位资产、Profiler、诊断。
4. Registry/Cooked/Pak 精确磁盘布局、校验算法、映射表与兼容测试。
5. Streaming/HTTP 参数性能调优与跨平台实测（架构已确认）。


## 附录：VFS / IO 详细设计

以下保留独立 IO 设计的详细内容；若与正文冲突，以正文为准。

# Gneiss VFS / IO 架构设计 v0.1

> 状态：设计草案（未实现、未编译验证）\
> 技术：C++20、LLVM 格式（2 空格）、STL 风格 `snake_case` 命名\
> 适用：Windows / Linux / macOS / Android / iOS / Emscripten\
> 更新：2026-11-23

## 1. 设计结论

采用 **File-oriented VFS + 无共享游标的异步 `file_handle` + Mount Table + 平台 IO 后端**。

- Native：引擎创建一个专用 IO 事件循环线程，在该线程创建、运行和关闭 `uv_loop_t`；文件 IO 使用 libuv 的 `uv_fs_*` API。libuv 的文件操作一般由其内部线程池实际执行，完成回调回到 IO loop 线程。因此“Game + Render + IO”是三个引擎主线程，**不是整个进程只有三个线程**。
- Web：单线程浏览器主循环 + Fetch（可使用 Emscripten Fetch 适配）；网络等待不阻塞主线程。Game 和 Render Executor 是同一物理线程的不同调度阶段。
- Core Async：`task<T>`、`completion_state<T>`、`executor`、`async_runtime` 不依赖 libuv。平台 IO 后端将完成事件送入 `completion_state`，再由指定 Executor 恢复等待协程。
- VFS：只负责 URI 解析、Mount 选择、文件打开与读取；不理解 `asset_id`、纹理、Mesh、GPU。
- 第一版只读。`user://`、`cache://` 保留命名空间，写入另行设计。
- SDK / Plugin ABI 暂不考虑；Engine 和 Editor 使用兼容的同一工具链构建。

### 1.1 模块依赖

```text
gneiss::core::async
       ↑
gneiss::io::core (file_handle / file_state / file_system)
       ↑
gneiss::io::vfs (uri / mount_table / virtual_file_system)
       ↑
gneiss::asset / package / scene

gneiss::io::native  ──→ libuv
gneiss::io::web     ──→ browser fetch
```

`io::native`、`io::web` 均实现 `io::core` 的接口，不能让 `asset::manager` 或 `virtual_file_system` 直接依赖 libuv。

## 2. 线程与协程调度

### 2.1 Native

```text
Game Thread             Render Thread               IO Loop Thread
Game Executor           Render Executor             uv_loop_t
     │                        │                          │
     │ read_at_async()        │                          │
     └────────────── post submit ───────────────────────►│
                                                       uv_fs_read()
                                                       (libuv worker pool)
                                                          │
                                                completion callback
                                                          │
                      completion_state::try_complete() ◄──┘
                               │
                     Game Executor::try_post()
                               │
                    resume coroutine on Game Thread
```

`uv_fs_read()` 必须由 IO loop 所属线程提交；跨线程请求通过线程安全队列 + `uv_async_send()` 唤醒。`uv_async_send()` 只负责通知，队列及其同步由引擎实现。

### 2.2 Web

```text
Browser Main Thread:
  game_executor.pump()
  logic_world.update()
  render_sync.extract() / render_world.apply()
  render_executor.pump()
  renderer.render()

Fetch 完成回调 → completion_state → executor 队列 → 下一安全阶段恢复
```

`co_await` 只挂起当前协程；不能在 Web 主线程调用阻塞等待，也不能期望单个耗时解码函数因为处于协程中就自动分帧。

## 3. 公共 IO API（草案）

### 3.1 基础类型

```cpp
namespace gneiss::io {

using file_offset = uint64_t;
using file_size = uint64_t;
using byte_buffer = std::vector<std::byte>;

enum class io_errc : uint8_t {
  none,
  not_found,
  invalid_path,
  invalid_handle,
  permission_denied,
  unsupported,
  out_of_range,
  network_error,
  timeout,
  cancelled,
  corrupted_data,
  resource_exhausted,
  shutting_down,
  unknown
};

struct io_error {
  io_errc code = io_errc::none;
  std::string uri;
  std::string message;
  int native_code = 0;
};

template <typename T>
using io_result = gneiss::result<T, io_error>;

} // namespace gneiss::io
```

`gneiss::result` 是待实现/选型的 C++20 Result 类型；`std::expected` 属于 C++23，不作为本方案的 C++20 前提。

### 3.2 无共享游标的文件句柄

```cpp
namespace gneiss::io {

class file_state {
public:
  virtual ~file_state() = default;

  virtual file_size size() const noexcept = 0;

  virtual async::task<io_result<byte_buffer>> read_at_async(
      file_offset offset,
      file_size size,
      async::cancellation_token cancellation) = 0;
};

class file_handle {
public:
  file_handle() = default;
  explicit file_handle(std::shared_ptr<file_state> state);

  bool valid() const noexcept;
  file_size size() const noexcept;

  async::task<io_result<byte_buffer>> read_at_async(
      file_offset offset,
      file_size size,
      async::cancellation_token cancellation = {}) const;

  async::task<io_result<byte_buffer>> read_all_async(
      async::cancellation_token cancellation = {}) const;

  void reset() noexcept;

private:
  std::shared_ptr<file_state> state_;
};

class file_system {
public:
  virtual ~file_system() = default;

  virtual async::task<io_result<file_handle>> open_async(
      std::string path,
      async::cancellation_token cancellation = {}) = 0;
};

} // namespace gneiss::io
```

约定：`open_async()` 成功后 `size()` 可同步、可靠地查询；HTTP 后端必须先获得可信长度，或下载并缓存整个文件，否则返回 `unsupported`。`read_at_async(offset, size)` 严格读取 `size` 字节；`size == 0` 返回空结果；越界/溢出返回错误；不共享 seek 游标。`read_all_async()` 是便利接口，受单次分配大小上限约束。

**生命周期注意**：由于 `task` 是 Lazy，成员协程在开始运行前就可能发生句柄 `reset()`。`file_handle::read_at_async()` 应通过非协程包装函数立即复制 `state_`，再把强引用按值传给实际协程；不能在首次恢复后才从可能已析构的 `this` 读取状态。所有异步接口的路径等输入应按值持有，不保存临时 `string_view`。

### 3.3 VFS / Mount

```cpp
namespace gneiss::io {

using mount_id = uint64_t;

struct mount_options {
  int priority = 0;
};

struct mount_info {
  mount_id id = 0;
  std::string prefix;
  int priority = 0;
};

class virtual_file_system {
public:
  io_result<mount_id> mount(
      std::string prefix,
      std::shared_ptr<file_system> backend,
      mount_options options = {});

  io_result<void> unmount(mount_id id);
  std::vector<mount_info> list_mounts() const;

  async::task<io_result<file_handle>> open_async(
      std::string uri,
      async::cancellation_token cancellation = {});

  async::task<io_result<byte_buffer>> read_all_async(
      std::string uri,
      async::cancellation_token cancellation = {});
};

} // namespace gneiss::io
```

第一版 URI 示例：`res://textures/hero.bin`、`engine://shaders/default.bin`。路径统一 `/`、保留大小写、拒绝越界 `..`、Mount 前缀必须在路径段边界匹配。Native 根目录访问必须额外处理符号链接/重解析点逃逸问题。优先最长前缀，其次 priority；仅 `not_found` 可继续查询下一个 Overlay Mount，其他错误向上返回。正式 Web 构建优先通过 Registry 精确定位，避免对多个 HTTP Mount 逐一探测。

`unmount()` 只影响新请求；已开始的 open 和已打开的 `file_handle` 继续持有后端引用，直到操作结束。

## 4. Native：libuv IO Context

### 4.1 核心对象

```cpp
namespace gneiss::io {

class libuv_io_context {
public:
  libuv_io_context();
  ~libuv_io_context();

  io_result<void> start();
  bool try_post(std::function<void()> operation);

  void request_stop();
  void join();
  bool is_io_thread() const noexcept;

private:
  void run();
  void drain_pending();

  // uv_loop_t / uv_async_t 的创建、运行和关闭
  // 均由 run() 所在的 IO 线程执行。
  std::thread thread_;
  std::mutex mutex_;
  std::queue<std::function<void()>> pending_;
};

class native_file_system final : public file_system {
public:
  native_file_system(
      std::shared_ptr<libuv_io_context> context,
      std::filesystem::path root);

  async::task<io_result<file_handle>> open_async(
      std::string path,
      async::cancellation_token cancellation = {}) override;

private:
  std::shared_ptr<libuv_io_context> context_;
  std::filesystem::path root_;
};

} // namespace gneiss::io
```

`libuv_io_context` 的 `uv_loop_t`、`uv_async_t` 最好放在私有实现（PImpl）中，避免公共头依赖 libuv。`start()` 必须等待 IO 线程报告 loop 和 wakeup 初始化成功后才返回；失败时完整回滚。`try_post()` 在关闭开始后拒绝新请求。`request_stop()` 不等于立即终止 loop。

### 4.2 libuv 请求对象

- `uv_fs_t`、`uv_buf_t`、读写缓冲区、文件状态、CompletionState 必须在异步操作期间保持有效。
- 在 IO loop 线程提交 `uv_fs_open`、`uv_fs_fstat`、`uv_fs_read`、`uv_fs_close`。
- 每个已初始化的 `uv_fs_t` 请求结束后调用 `uv_fs_req_cleanup()`；同步提交失败路径也必须遵守 libuv 的清理要求。
- `uv_fs_read()` 可能短读，严格读取需要检查返回值并继续读取剩余范围。
- `uv_cancel()` 只尝试取消尚未开始的工作；取消后仍需等待完成回调，不能提前释放请求内存。
- `uv_fs_close()` 也应作为受管理的关闭操作，不能在读取未结束时抢先关闭描述符。
- libuv 线程池可能被文件操作和其他 `uv_queue_work()` 任务共享；避免在该线程池里执行长时间 CPU 解码。

### 4.3 关闭顺序

1. AssetManager 停止发起新请求。
2. VFS 和 IO Context 进入 stopping，拒绝新的提交。
3. 请求取消尚未完成的 IO，等待每个请求完成/取消回调。
4. IO loop 继续运行以处理文件关闭和回调。
5. 关闭 `uv_async_t` 等活跃 libuv handle，等待 close callback。
6. `uv_loop_close()` 成功后退出 IO 线程，并 `join()`。
7. 排空 Game/Render Executor 中的完成通知，确保协程和文件状态安全结束；具体跨模块 Shutdown 应由 AsyncRuntime 协调，不能在 Executor 提前关闭后再等待恢复。

不能简单 `uv_stop()` 后立即释放 loop：仍在进行的请求和活动 handle 可能导致 `uv_loop_close()` 返回 `UV_EBUSY`。

## 5. Web：Fetch File Backend

```cpp
namespace gneiss::io {

class web_fetch_file_system final : public file_system {
public:
  web_fetch_file_system(
      std::string base_url,
      http_client &client);

  async::task<io_result<file_handle>> open_async(
      std::string path,
      async::cancellation_token cancellation = {}) override;
};

} // namespace gneiss::io
```

- `http_file_state` 保存 URL、可靠文件长度、内容版本信息、HTTP Client 的有效所有权/生命周期令牌。
- `open_async()` 优先使用 Manifest 已知的长度和版本；否则尝试 HEAD 或 Range 探测；不支持随机访问时可整包下载缓存或返回 `unsupported`。
- `read_at_async()` 通过 Fetch 请求 `Range: bytes=start-end`；检查 `206`、`Content-Range`、实际字节数、资源版本。服务器返回 `200` 时不得直接当作请求范围成功。
- Fetch 完成回调只调用 `completion_state::try_complete()`，再由 Executor 在安全阶段恢复协程。
- Web 资源解码和 GPU 上传需要独立的分帧预算；`co_await` 不会自动中断耗时同步函数。
- Bootstrap Manifest / Registry / 默认资源可以 preload 到 MEMFS，也可以启动时异步 Fetch；大型资产优先按需读取。

## 6. Memory 与 Package 后端

`memory_file_system` 提供测试及 Bootstrap 数据，`open_async()` 可以立即完成但仍遵循统一异步语义。

`package_file_system` 后续实现 `file_system`，持有底层 `file_handle` 和 Package Index；每个包内文件通过逻辑偏移映射到父文件范围。压缩资产必须以独立可寻址 Chunk 组织，不能假设压缩数据可直接偏移读取。

```text
virtual_file_system
  ├── memory_file_system
  ├── native_file_system → libuv_io_context
  ├── web_fetch_file_system → browser Fetch
  └── package_file_system → parent file_handle → 任意后端
```

## 7. AsyncRuntime 边界与完成语义

- `task<T>`：单消费者、Lazy、move-only，表达一次异步计算。
- `completion_state<T>`：保存结果、完成通知与订阅状态。
- `shared_operation<T>`：多等待者共享一个操作。
- `executor`：管理 Job 队列及执行阶段。
- `async_runtime`：`spawn()`、任务所有权、取消、Shutdown。
- `libuv_io_context`：只管理 Native IO loop 和 libuv 请求，不拥有 AssetManager 或 Coroutine Frame。

**默认恢复到发起等待时的 Executor**，由 Awaiter 捕获当前执行上下文并通过队列投递；不能由 libuv 完成回调直接 `resume()`。要处理 `await_suspend()` 与完成同时发生、等待者注销、Executor 停止以及 DLL 卸载竞态。

## 8. 文件与对象结构

```text
gneiss/
├── core/
│   ├── result.hpp
│   └── async/
│       ├── task.hpp
│       ├── executor.hpp
│       ├── async_runtime.hpp
│       ├── completion_state.hpp
│       ├── shared_operation.hpp
│       └── cancellation.hpp
├── io/
│   ├── core/
│   │   ├── io_error.hpp
│   │   ├── file_handle.hpp
│   │   ├── file_state.hpp
│   │   └── file_system.hpp
│   ├── vfs/
│   │   ├── uri.hpp
│   │   ├── uri.cpp
│   │   ├── mount_table.hpp
│   │   ├── mount_table.cpp
│   │   ├── virtual_file_system.hpp
│   │   └── virtual_file_system.cpp
│   ├── native/
│   │   ├── libuv_io_context.hpp
│   │   ├── libuv_io_context.cpp
│   │   ├── native_file_system.hpp
│   │   ├── native_file_system.cpp
│   │   ├── native_file_state.hpp
│   │   └── native_file_state.cpp
│   ├── memory/
│   │   ├── memory_file_system.hpp
│   │   └── memory_file_system.cpp
│   ├── web/
│   │   ├── web_fetch_file_system.hpp
│   │   ├── web_fetch_file_system.cpp
│   │   └── web_fetch_file_state.hpp
│   └── package/                   # 后续版本
│       ├── package_file_system.hpp
│       ├── package_file_state.hpp
│       └── package_index.hpp
└── tests/
    ├── test_task.cpp
    ├── test_uri.cpp
    ├── test_mount.cpp
    ├── test_file_handle.cpp
    ├── test_libuv_io_context.cpp
    ├── test_native_file_system.cpp
    ├── test_web_fetch_file_system.cpp
    └── test_io_shutdown.cpp
```

## 9. 开发顺序

| 步骤 | 内容 | 验收 |
|---|---|---|
| P0 | `task<T>` / Executor / CompletionState 基础 | 嵌套等待、恢复线程、关闭竞态测试 |
| P1 | IO Core、`memory_file_system` | 随机读取、空读、EOF、共享句柄 |
| P2 | URI、Mount Table、VFS | 路由、优先级、unmount、路径安全 |
| P3 | `libuv_io_context` | start、跨线程 post、stop、join、无活跃 handle 泄漏 |
| P4 | `native_file_system` / `native_file_state` | open、fstat、并发 read、短读、取消、close |
| P5 | `web_fetch_file_system` | Fetch、Range、HTTP 错误、主循环非阻塞 |
| P6 | 与 AssetManager 的最小 Blob 加载演示 | Native/Web 同一调用 API、Single-flight、Shutdown |
| P7 | Package 后端（后续版本） | 本地和 HTTP Range 读取相同 Pak |

### V0.1 强制测试

- Game Thread 发起读取后继续 Update；Web Fetch 期间持续渲染。
- 同一文件句柄多个并发 `read_at_async()`，结果互不干扰。
- `file_handle.reset()` 后，已经发起的读取仍可安全结束。
- `unmount()` 后旧句柄有效，新 open 不再命中该 Mount。
- IO 请求提交失败、短读、取消、关闭时无悬空 `uv_fs_t` / buffer。
- `completion_state` 完成与订阅并发，不丢失通知、不重复恢复。
- HTTP Range 返回 200、206、416 及错误长度时有明确处理。
- Engine 退出前 libuv loop、文件句柄、Fetch 回调和 Coroutine 都已静止。

## 10. 暂不实现 / 待讨论

- 写入、原子保存、重命名、目录枚举、文件监听。
- `read_into_async()` 的外部缓冲所有权与零拷贝策略。
- Pak Chunk 格式、压缩算法、HTTP Cache、IndexedDB。
- Asset Manifest / Registry 的二进制布局与 AssetId 编码。
- libuv 线程池大小与 CPU 解码 JobSystem 的资源竞争。
- 动态库热卸载及第三方插件稳定 ABI。

## 11. 最小调用示例（接口草案）

```cpp
gneiss::io::virtual_file_system vfs;

auto native_fs = std::make_shared<gneiss::io::native_file_system>(
    io_context, "./assets");

auto mount_result = vfs.mount("res://", native_fs);
if (!mount_result) {
  // 报告挂载失败
}

// 在协程内部：
auto opened = co_await vfs.open_async("res://textures/hero.texture");
if (!opened) {
  co_return;
}

auto bytes = co_await opened->read_at_async(0, 64);
if (!bytes) {
  co_return;
}

// 解析文件头
```

Web 只替换为 `web_fetch_file_system` 的 Mount；上层 VFS / AssetManager 接口不变。

---

**设计基线**：首先验证 `libuv_io_context + native_file_system + completion_state` 的生命周期，再扩展 HTTP、Pak 和资产格式。以上代码为 API 草案，正式开发应按模块编译验证，并用压力测试证明异步安全性。
