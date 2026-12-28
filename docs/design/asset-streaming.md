<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 分块读取与驻留预算

[目标设计](README.md) · [资产需求、版本发布与关闭](asset-manager.md) · [场景提取与多视图呈现](rendering.md) · [音频播放、流送与设备关闭](audio.md)

两个视图或播放器可共享内容，各自的需求、进度和释放时机仍须独立。检查预算不足、换版和最后一次使用。

## 流送与驻留 SR01–SR21

- SR01 共享 Chunk 机制，Texture/Mesh/Audio 独立领域策略。
- SR02 Residency State 独立于不可变 Asset Version。
- SR03 Artifact Snapshot 固定 Descriptor/Locator/Storage Lease，支持后续 Chunk 读取。
- SR04 Project 资源环境持有独立 Chunk Service，Asset Manager 与领域 Controller 共享。
- SR05 Chunk Key = Artifact Identity + Chunk ID；首版逻辑 Cache，物理 Block Cache 延后。
- SR06 Chunk Single-flight 共享 Producer，等待者取消不直接取消其他需求。
- SR07 持续 Demand 与 Request/Operation/Residency 分离，更新需求而非每帧启动 Task。
- SR08 分类优先级 realtime_critical/required_base/visible/prefetch/background，类别内评分、公平接纳；不承诺硬实时。
- SR09 Texture Mip Tail 优先，Desired/Target/Requested/Resident 分离，连续合法采样范围。
- SR10 部分上传不等于物理显存节省；首版完整分配，动态分配及 sparse 后续。
- SR11 Mesh LOD Selection 与 Residency 分离，允许非连续 LOD，基础低精度回退。
- SR12 Audio 共享压缩 Chunk，Voice 独立 Decoder/Cursor/有界 PCM Ring；回调不等待 IO/锁/Job 或普通分配，欠载明确降级。
- SR13 共享预算协调与接纳，领域独立驱逐，不重写 Caors 内存设施。
- SR14 预留 Working Set，计入输入/输出/Staging/替换峰值，避免持有部分预算互等。
- SR15 帧反馈、异步完成、Audio 补充、Render 上传及退休分别推进。
- SR16 Hysteresis、最短驻留、延迟驱逐；压力可打破软缓存策略但不能失效强 Lease。
- SR17 Asset Handle 保护约定基础数据，不固定全部 Chunk；Artifact/Chunk/GPU Lease 分层。
- SR18 GPU Eviction 停止新使用，Retirement 等待完成，实际释放才归还预算；统计避免重复计费。
- SR19 Publication Token 固定 Artifact Identity、Resource Generation、Chunk；旧结果不得上传到新版本，可服务合法旧消费者。
- SR20 CPU Visibility Feedback 优先，GPU Feedback 延后。
- SR21 先 Chunk Service，再 Texture、Mesh、Audio、动态 GPU 分配及高级优化。

候选 API：`chunk_service::load_async(artifact_snapshot,chunk_id,options)` 异步返回 chunk_snapshot；`find_resident` 无 IO；Demand 包含 consumer/key/priority/deadline。Chunk Snapshot 保活不可变 Backing，物理预算按 Backing 计费。GPU 上传完成前不标记 Resident。具体 Caors/Granit 接口未验证。

## ASR01–ASR48

| ID | 契约 |
|---|---|
| ASR01 | CPU Base、CPU Chunk、GPU Residency 分离 |
| ASR02 | Residency State 独立于不可变 Asset Version |
| ASR03 | Residency 变化不产生新的 Asset 内容版本 |
| ASR04 | Texture、Mesh、Audio 使用独立领域 Controller |
| ASR05 | 不建立理解所有领域语义的全局 Streaming Manager |
| ASR06 | Project 资源环境拥有共享 Chunk Service |
| ASR07 | Asset Loader 与领域 Controller 共享 Chunk Service |
| ASR08 | Artifact Snapshot 固定逻辑内容及必要存储寿命 |
| ASR09 | Chunk Key 使用 Logical Artifact Identity + Chunk ID |
| ASR10 | Chunk Key 不包含物理 Package 布局 |
| ASR11 | Chunk Snapshot 保活固定不可变字节 |
| ASR12 | 首版不引入独立 Chunk Handle |
| ASR13 | Chunk Range 复用完整 Chunk 及拥有型 Slice |
| ASR14 | Chunk Single-flight 共享实际 Producer |
| ASR15 | Waiter 取消与 Producer 取消分离 |
| ASR16 | Cache Eviction 与实际 Backing Reclamation 分离 |
| ASR17 | 首版采用基础 LRU 及可选优先级策略 |
| ASR18 | 预算跟随实际 Backing，不重复计费；Slice 控制块另计。零拷贝非永久要求，允许复制小 Slice 解除大 Backing 保活，复制峰值须接纳。预算归属移交先保证目标覆盖，失败保留原责任，不产生无额度覆盖；重叠额度不等于物理分配增加。 |
| ASR19 | 持续 Demand 与单次 Request 分离 |
| ASR20 | Desired、Target、Requested、Resident 分离 |
| ASR21 | Demand Aggregation 由具体领域决定 |
| ASR22 | 领域独立决策，统一优先级协议 |
| ASR23 | 优先级支持有效需求提升及基本公平性 |
| ASR24 | Texture 首版完整 GPU 分配及部分 Mip 上传 |
| ASR25 | 部分上传不承诺减少 GPU 实际分配 |
| ASR26 | Texture 优先准备 Mip Tail |
| ASR27 | Texture 只发布连续合法采样范围 |
| ASR28 | Mesh LOD Selection 与 Residency 分离 |
| ASR29 | Mesh 支持非连续 LOD 驻留 |
| ASR30 | Mesh 优先准备基础低精度 LOD |
| ASR31 | Audio 共享不可变压缩 Chunk |
| ASR32 | Audio Voice 独立拥有 Decoder、Cursor 和 PCM Ring |
| ASR33 | 实时 Audio Callback 不等待 IO、Job 或阻塞锁 |
| ASR34 | Audio 欠载具有明确降级策略 |
| ASR35 | CPU Chunk、Staging、GPU Resource 分别管理释放条件 |
| ASR36 | GPU Retirement 等待实际使用结束 |
| ASR37 | GPU Budget 在实际释放后归还 |
| ASR38 | Streaming Publication Token 固定 Artifact 与 Resource Generation |
| ASR39 | 旧 Chunk 不得上传到新版本 GPU Resource |
| ASR40 | Cache、Working Set、Throughput 预算分离；分阶段接纳请求/有界 Header/Decode/Upload/Publication，覆盖输入、Scratch、输出重叠峰值；未知成本使用可靠上界或受控分配，隐藏分配明确限制，不虚构硬预算。Reload 不破坏合法旧 Current |
| ASR41 | 下游容量不足时限制新的低优先级请求；队列限制字节及必要对象数量，计入已接纳 Producer 未来输出；下游容量反馈限制上游新工作，复用 Reservation/Permit，不新增通用 Credit Framework；优先级不绕过硬预算或合法寿命，重试须有进展或失败策略 |
| ASR42 | Hysteresis 与延迟驱逐避免需求抖动 |
| ASR43 | 内存压力不能强制失效合法 Snapshot |
| ASR44 | 帧级 Visibility Demand 与持续业务需求分离 |
| ASR45 | 首版使用 CPU Visibility Feedback |
| ASR46 | Streaming 不阻塞普通 Game / Render Update |
| ASR47 | 首版不实现 Sparse / Virtual Texture |
| ASR48 | 高级 Streaming 不阻塞基础 Chunk Service 实现 |

## 虚拟纹理扩展边界

ASR47 保持不变。首版按 ASR24–27 流送普通纹理，以下约束用于评审后续虚拟纹理（Virtual Texturing，VT）方案。
首版无需为此增加页表、反馈通道或公共接口。

- **资产身份**。同一材质槽始终引用逻辑纹理，例如 `asset::ref<texture>`。构建目标决定可用表示，
  渲染服务选择兼容的采样路径。场景、ECS 和业务代码不持有物理页、页表或设备句柄。
- **构建与寻址**。按 [SI08](asset-pipeline.md#子资产身份) 将页作为产物内部数据。
  页可由产物身份、mip 层级和页坐标定位，无需独立 GUID。逻辑页、读取块和 GPU 物理槽分别寻址。
  多页可以共用一个 Chunk。若允许块内独立读取，索引、范围和摘要须满足[局部读取要求](artifact-format.md)。
- **需求与驻留**。纹理控制器聚合多视图需求，按预算请求数据。渲染服务管理 GPU 映射和物理槽。
  多个纹理可共享物理缓存，按实际分配计费。淘汰页面只增加可复用槽位，不能据此扣减已分配显存。
- **发布与回收**。先保证粗级回退可用。细页上传可安全采样后才能发布映射。缺页或读取失败时继续采样
  已驻留的粗级。回收时先让新绘制避开旧映射，再等所有使用旧映射的 GPU 工作完成，最后复用物理槽。
  按 SR19 核对产物版本、资源代次及页请求，迟到结果不得覆盖新映射。

后续验收应覆盖同一材质切换普通与虚拟表示、两个视图同时请求同一页、细页损坏时回退、
热重载后旧请求完成，以及旧帧仍在使用物理槽时触发淘汰。普通纹理路径应能在关闭 VT 时独立运行。
页尺寸、边界扩展、反馈来源、软件页表与硬件稀疏驻留的取舍，以及 Granit 提供哪些通用能力，留待原型验证。

## 对象与 API 草案

Project 拥有 Chunk Service，与 Asset Manager、Storage 并列。领域 Controller 聚合需求，不自行重复缓存。Artifact Snapshot 固定 descriptor、logical identity、resolved storage、lease 及必要 reader state；Chunk Snapshot 只保活字节，不强制保活 Asset Version 或 Cache Entry。访问权限和 storage context 必须兼容，缓存不能绕过接纳或权限。

```cpp
struct chunk_key { logical_artifact_hash artifact; chunk_id chunk; };
class chunk_snapshot {
public:
    explicit operator bool() const noexcept;
    chunk_key key() const noexcept;
    std::span<const std::byte> bytes() const noexcept;
    uint64_t size() const noexcept;
    shared_byte_buffer buffer() const;
};
class chunk_service {
public:
    task<asset_result<chunk_snapshot>> load_async(artifact_snapshot, chunk_id, request_options = {});
    std::optional<chunk_snapshot> find_resident(chunk_key) const;
    chunk_service_stats stats() const;
};
```

范围读取为完整 Chunk 加拥有型 Slice，不另建 range cache。Producer 使用 Caors Shared Completion，独立 Waiter 取消；无需求时按阶段尝试撤销，直到实际终止才释放在途资源。LRU 首版，访问记录同步方式待验证。Cached/Pinned/In-flight/Reclaimable/Allocated Bytes 可能重叠；驱逐仅释放缓存所有权，实际预算随 backing 最后拥有者归还。

## 领域控制与预算

Desired/Target/Requested/Resident 分离。Texture 聚合最小 first mip，Mesh 聚合 LOD 集合，Audio 聚合 Voice 时间区间。帧反馈与持续预加载/基础需求/播放需求分离。优先级 realtime_critical、required_base、visible、prefetch、background，类别内 importance，基本公平及 aging，不承诺硬实时。迟滞与最短驻留、延迟驱逐属于可调策略；历史帧数仅候选，持续时间可进一步评估。

Texture 首版完整 GPU 分配，Mip Tail 优先，只有连续且安全可采样的范围才能发布；部分上传不等于显存回收。Mesh 低精度基础 LOD 优先，非连续集合，绘制选择合法回退。Audio 共享压缩 Chunk，Voice 独立 decoder/cursor/有界 PCM ring；回调不等待、不普通堆分配，欠载静音等明确降级。

CPU Chunk 在最后借用结束后释放；Staging 在 GPU 不再读取后释放；GPU Resource 的回收须满足所有权、借用与全部实际使用条件。Granit 提供底层完成及安全销毁能力（待验证），不另建通用 Fence Manager。Streaming token 固定 artifact、resource identity/generation、chunk/subresource；提交上传前重新验证接纳及目标，旧结果可服务合法旧资源，不得写入新版本。

CPU Base、Chunk、IO in-flight、Decode Working Set、Staging、GPU allocation、每帧 upload throughput 分别限额；共享实际分配不重复计费。考虑输入输出及新旧资源重叠峰值，避免部分预算互等；下游积压限制上游接纳。领域独立驱逐，不能强制失效合法 Snapshot。Controller 按帧聚合与调度新需求，不等待全部 streaming 完成。必要交付、取消及资源清理独立于普通帧推进；实际执行域显式绑定。

## GPU 反馈接入

对应[驻留与反馈](granit-integration.md)。按 View 来源维护仍有效的贡献，先验证场景、资源关联和反馈时序，再与持续需求合并。完整空集合只撤销该来源在声明范围内的贡献；本次没有消息不能当成空集合。相同请求复用已有工作；改变目标时重新计算优先级，取消等待不提前归还实际占用。

验收时分别记录需求变化、实际读取与上传次数、发布范围、未释放旧版本和真实峰值。已排队的旧反馈不能恢复已关闭 View 的需求。无普通帧时不得依赖新的可见性反馈完成已接纳资源的清理。

## 多视图驻留与换版验收

同一 Device 上同一纹理版本，mip 0 最精细。Game 需要 2–7，Debug 需要 0–7，另有预加载需求 5–7。下表仅表示期望范围，实际发布受预算、连续性和完成条件限制。

| 输入 | 期望范围 | 判定 |
|---|---|---|
| 三方有效 | 0–7 | 兼容需求共享实际上传及分配。 |
| Debug 本轮没有反馈 | 0–7 | 来源仍有效且未触发过期策略时，缺报不清空需求。 |
| Debug 关闭后旧反馈晚到 | 2–7 | 撤销该来源，拒绝旧反馈，不能推断 0、1 级已释放。 |
| Game 报告其范围内的完整空集合 | 5–7 | 保留预加载。部分更新不得清除声明范围外的需求。 |

若当前已发布 4–7，mip 2 先完成时仍不能跨过缺口 3。随后 3 就绪且状态合法，才可提供 2–7。若这期间资产换版，旧完成只收尾旧操作。Mesh 的离散 LOD 不套用连续 mip 判定。

预算示例：同一池中已有 72 MiB，含两个视图共享的旧纹理 24 MiB。新版本需要独立的 40 MiB，切换峰值至少为 112 MiB。若硬上限是 100 MiB，不得按预计回收后的 88 MiB 接纳。关闭视图、停止选择旧绑定或缩小采样范围都不会自动归还物理预算。暂存和预留按所属池另核，同一分配不重复计费。见[场景同步、视图与资源释放](rendering.md)。

## 同一音源的两条播放流

ASR31–34 验收采用两个共享压缩输入的流式 Voice。A 跳转至新位置，B 持续顺序播放。让 A 的旧读取在新解码开始后返回，验证其结果不进入新区间，也不替 B 重置游标。让 A 在 PCM Ring 满、设备暂停消费时停止。生产者必须能响应停止，无需靠混音继续取样来腾出空间。按输入共享、每路解码工作集和 PCM 容量分别记录峰值与最后释放。实时回调资源边界及欠载示例见[音频播放与回收](audio.md)。
