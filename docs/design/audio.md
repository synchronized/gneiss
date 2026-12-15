<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 音频播放、流送与设备关闭

[目标设计](README.md) · [分块读取与驻留预算](asset-streaming.md) · [宿主、执行域与关闭](runtime-lifecycle.md)

同一音源可产生多次播放。检查每条流的游标、实时回调可执行的工作和设备停止后的回收责任。

## GR01 音频上下文与实时边界

本页依据 GR01 整理，未恢复缺失的 AU01–21 原文。AUD-D01/02/03=A：miniaudio 首版唯一后端，内部适配边界；优先复用其 mixer/DSP；每 Audio World 一个活动 Listener。
- Audio Context 由宿主拥有，单设备、多 Audio World 和全局音频；Voice Pool、Mixer、Streaming Manager、Bus 路由归 Context。Source 是配置，Voice 是一次播放；非拥有 index+generation handle，销毁 handle 不停止播放。play 接受请求可 Pending；stop/pause/resume/volume/pitch/position/status。ECS source 保存 clip ref、volume、pitch、loop、spatial、play_on_start；listener 保存 enabled；运行时状态不序列化。一次性声音无需 Entity。
- Bus 树：Master/Music/SFX/Voice/UI，稳定持久身份与运行时 handle 分离；volume/mute/fade/基础效果链，拒绝环；send/return、sidechain 延后。
- Control 域统一提交预分配有界 SPSC 命令；实时 callback 只应用命令、读 PCM、混音输出，不等待锁、分配普通堆、IO、Meta 或恢复协程；完成通知与最终引用释放、复杂析构移交 Control。通用 Executor 不承诺实时安全。
- 同一 Audio Asset 支持 resident/streaming；共享 metadata、resident PCM、压缩 chunk；每 streaming voice 独立 decoder、游标、PCM ring。Artifact Reader/IO→Project 共享 Chunk Service→解码执行域→PCM ring→mixer（Web 单线程不能假设有后台 Worker）；缓存及取消遵循 [Streaming](asset-streaming.md)。Opus/PCM 优先，Vorbis 可选；seek/preroll/loop；underrun 对缺失部分输出静音并计数，缺失部分不推进媒体游标。
- RH +Y up -Z forward，米；Listener/Emitter 使用 World Transform 与明确速度。距离衰减、方向性、panning、Doppler；HRTF/遮挡/房间混响延后；Physics 查询在普通域。
- Voice 容量、resident PCM、stream PCM、decoder 分别预算；超限拒绝或按优先级/距离/音量替换；virtual voice 延后。Game/Real/Sample Clock 独立；World 暂停不自动停止全局音乐/UI。Web 设备解锁前不阻塞、不无限积累；headless 不强制设备。
- 关闭：先区分单个 Voice、单个 Audio World 与整个 Context。关闭目标的普通接纳，取消相关解码与读取需求，停止相关混音访问，并行排空在途访问。仅整体关闭时要求设备停止回调。Context 销毁前所有 Audio World 已解除访问。逐项释放条件见下文。
- AU-M01–08：设备/PCM；Voice/queue；resident asset；bus/fade；ECS/spatial；Opus/stream/seek；Web/关闭；实时安全验收。后端版本、解码依赖、实时安全待验证。

### 音频输入、输出与回收

1. **控制入口。** 来自不同 System 或任务的请求由 Audio Control 汇总，再由唯一生产者送入有界 SPSC 命令队列。普通请求未接纳时明确拒绝并处理未转移的资源。已接纳的 Pending 播放必须能到达明确结果，不能因停止命令暂时无法入队就提前释放 Voice。
2. **实时端。** 回调只访问已准备的命令、分配好的混音状态与可用 PCM。命令队列、反向完成通知和 PCM Ring 是三种不同的容量限制。反向通知已满时仍需让 Control 找回结束事实。例如预留每槽的结束标记，Control 按代次核对并回收。此为候选实现，不能在回调里阻塞、扩容、执行复杂析构或直接恢复协程。
3. **播放与换位。** 每个流式 Voice 独立维护解码器和游标。Seek、停止、抢占或重启后，迟到的数据须验证播放身份与本次解码区间。相同 Voice 内 Seek 未必改变槽位代次，只比较 Voice Handle 仍可能收下旧 PCM。可使用请求代或等价的排空隔离。不得在混音仍读旧区间时直接重置或覆盖该存储。
4. **欠载。** 在同采样率、单位播放速度且无额外变速处理的用例中，设备请求 512 帧，仅有 320 帧可用。输出 320 帧内容和 192 帧静音，输出时间经过 512 帧，媒体游标只推进 320 帧。一次欠载不等于播放结束。重采样和变速另按真实消耗核对。
5. **回收。** 句柄失效、听不到声音、播放终态、混音停止访问、解码和 IO 静默是不同事实。只释放已满足实际依赖的部分。共享 Chunk 可继续由其他 Voice 保活，无需全局空闲。旧结果不覆盖新播放，仍要解除自身的保活与预算。

### 停止范围与 Web 无回调路径

| 范围 | 必须完成 | 仍可继续 |
|---|---|---|
| 单个 Voice | 撤销自身请求，解除混音及解码对旧状态的访问，核对结束事实 | 同资产的其他 Voice 独立播放 |
| 单个 Audio World | 拒绝该域新播放，解除 Listener、Emitter 及相关 Voice 对域状态的访问。仍需存活的清理数据必须独立拥有 | 同设备其他 World、全局音乐与 UI 可继续 |
| 整个 Audio Context | 所有 Audio World 解除访问，覆盖全局播放，后端证明不会新进入回调且已进入者退出，排空解码、IO 和必要清理 | 只保留必要的 Control、宿主与依赖服务进度，直到完成释放 |

Web 解锁前、设备挂起或停播后，不能假设还会有一次混音回调来消费 Stop。若尚未把状态交给实时端，Control 可按实际所有权撤销。已移交的数据必须取得后端静默证据或完成合法交接后才能处理。若无法取得证据，记录阻塞原因，不以超时或一次无声输出代替。单线程配置检查解码、预填和清理的单次成本。miniaudio 的实际回调执行域、解锁流程、停止握手和浏览器支持仍待按选定版本核验。
