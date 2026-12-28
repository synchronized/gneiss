<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 编辑器与运行宿主协议

[目标设计](README.md) · [作者文档、撤销与保存](editor.md) · [场景提取与多视图呈现](rendering.md)

沿独立启动、握手、检查、拾取和断线核对消息身份。连接断开或旧响应迟到时不能把结果投递给新会话。

- GER01: 独立进程及网络通信
- GER02: Protocol 与 Transport 分离
- GER03: TCP Loopback 首版
- GER04: WebSocket 后续扩展
- GER05: In-memory Test Transport
- GER06: 不强制 gRPC
- GER07: Domain + Operation 类型化协议
- GER08: Request/Command/Event/Stream 分离
- GER09: 明确背压
- GER10: Framing 与领域验证分离
- GER11: Caors Async
- GER12: 网络线程不直接访问 World
- GER13: Mailbox 与安全点
- GER14: Timeout 不代表未执行
- GER15: 修改请求不默认自动重试
- GER16: Session/Connection/Request 身份分离
- GER17: 重连终止旧 Pending
- GER18: Handshake/Capability
- GER19: 按需 Inspector；Local 修改 Authoring，Remote 通过 RPC 安全点解析 Native Access，首版优先只读。写入按实际语义验证身份、incarnation、必要 revision 或明确授权的当前值覆盖；不强制每组件 revision。Protocol、Schema、Generation、Capability 分别验证，不默认迁移任意历史 RPC；不兼容时拒绝修改或重新获取 Schema。
- GER20: Snapshot/Delta 重同步
- GER21: 固定协议类型化 DTO
- GER22: 动态属性 Caors Value
- GER23: Caors Serialization/MessagePack 优先
- GER24: Protocol 不依赖 World/Editor/Runtime；独立 Wire Identity，显式 Adapter，见 GC-A07。
- GER25: 不下沉完整 RPC 至 Caors
- GER26: Network 与 File IO/VFS 分离
- GER27: Loopback + Session Authentication
- GER28: 远程显式启用
- GER29: Release 默认关闭调试
- GER30: AFR 重新实现

## 实现约束

Transport → Framing → Session → typed Protocol → domain handler. TCP byte stream explicit bounded framing, wire widths/endian/version; never memcpy C++ structs. In-memory first; TCP loopback; WebSocket later (browser client to explicit server). Request IDs scoped to connection epoch; Play Session, World, Entity, Subscription, Document Revision, Reflection Generation distinct. Handshake validates role, project/build/schema, negotiated domains and limits; session token via controlled launch channel. Remote authentication/encryption before exposure. Bounded queues: reliable control/response reject admission or disconnect explicitly; deltas resync on gaps; logs/profiler may drop with counters; stats coalesce. Network decode owns data, World coordinator snapshots/commits at legal safe points. Timeout/disconnect after admission can mean unknown outcome; no automatic mutation retry. Cancellation of observer does not prove remote cancellation. No raw ECS borrows in packets. Protocol DTOs independent of Engine, use wire identities rather than importing World types. Caors actual API and MessagePack availability verify before implementation. No legacy compatibility.

Directory protocol/include/gneiss/protocol and protocol/src/{framing,session,transports}; runtime/src/debug; editor/src/connection. Tests: fragmented/coalesced TCP, bounds, handshake mismatch, authentication, duplicate/late response, disconnect, queue saturation, unknown outcome, stale world/entity, delta resync, two-process ping. No network tests executed.

GC-A02：持久类型身份语义见 [Gneiss 接入](caors-integration.md)；Wire DTO 复用轻量稳定类型身份，具体编码待核验。

## GC-A07 — Wire Identity（Accepted，实施未验证）

| ID | 契约 |
|---|---|
| GC-A07.1 | Protocol 独立 Wire Identity，不依赖 World 类型。 |
| GC-A07.2 | Runtime Integration 显式转换 Native/Wire Identity。 |
| GC-A07.3 | 首版优先独立 Wire Token 加显式编码。 |
| GC-A07.4 | 不强制独立 Remote Entity 映射；直接编码不能满足身份保证时采用映射。 |
| GC-A07.5 | Editor 不解析 World/Entity/Component Token 内部表示。 |
| GC-A07.6 | Play Session、Connection、World、Entity、Component 作用域分离。 |
| GC-A07.7 | DTO 可继承明确的消息级身份上下文。 |
| GC-A07.8 | 复用 caors::guid、caors::meta::stable_type_id、caors::value；轻量头文件，不依赖 Reflection Runtime。 |
| GC-A07.9 | Protocol 不持有 Registry、Native Pointer、ECS Borrow。 |
| GC-A07.10 | Component Address 包含类型和运行时生命周期 Token。 |
| GC-A07.11 | 作者地址与运行时地址分离；来源映射可选，支持实例路径及无来源实体。 |
| GC-A07.12 | 最终身份、Schema、权限校验在 World 安全点执行。 |
| GC-A07.13 | 重连重新同步，终止旧 Pending/Subscription，不自动重试修改。 |
| GC-A07.14 | Wire 编码独立于 C++ ABI 和内部 Entity 布局。 |
| GC-A07.15 | 同一 Play Session 不重用 World Token；禁止 Entity Generation/Component Incarnation 回绕导致旧身份复活；Request ID 在 Connection Epoch 内不得产生歧义。显式安全编码或独立 Mapping 均允许；Wire Token 不授予权限。具体编码与耗尽处理待 N9 验证。RPC Error 使用独立稳定协议错误域及错误码，显式转换本地 Error；未知码安全处理，诊断拥有且有界，不传输 Category 地址或 C++ 内存表示，不以 Category 名称作为唯一协议身份（B05-D09）。 |
| GC-A07.16 | Token 不表示所有权或访问授权。 |

候选 DTO（名称、宽度、Codec 待核验）：`entity_address{play_session_id session, world_token world, entity_token entity}`；`component_address{entity_address entity, caors::meta::stable_type_id type, component_token component}`。Snapshot 可在消息头共享 session/world。持久身份与运行时 Wire Token 分离；身份不授予访问权限。Token 使用独立值类型，首版评估 uint64_t，不引入通用 Strong ID 框架。重连不必重新分配全部 Token，但旧缓存须经新 Snapshot 确认；停止 Play 后旧地址失效。验收覆盖跨 Session/World 错用、组件删除重建、回绕策略、重连及无作者来源实体。Caors stable_type_id 为已确认目标；使用交接验收后固定版本，实际 EnTT 编码及 Codec 待核验。

## 运行时视图控制

遵守 [RV01–06](editor.md)：RPC 负责模式、Camera、选择及调试控制，不要求传输像素；Viewport 身份绑定 Session/World，操作在授权执行域处理。具体 DTO、输入焦点和 Picking 实现待核验。

## Play 输入与修改边界

遵循 [Editor A03-D01/D02](editor.md)：Runtime 消费本次 Play Artifact Set；Local 作者事务不自动发送 Runtime 命令，Remote 修改不自动写回。未来显式 Live Edit 复用身份映射、安全点与事务；资产发布另有显式策略。

## C01 物理归属

Protocol DTO/Wire/Codec 归 protocol/；Editor 与 Runtime Adapter 分别归各产品，transport 按实际依赖确定。

## Picking 与选择的回程检查

按 GC-A07 和 RV 区分本地 Preview 与独立 Play 会话。远端选取由运行时在请求对应的视图和帧内表中解码，再按协议返回受作用域限制的身份。重连、目标更换、代理删除重建后不得把迟到结果交给新的操作。没有来源映射的对象仍可按有效运行时身份观察，不猜测同名作者对象。选择不自动取得写权限。见[场景同步、视图与资源释放](rendering.md)。

## 远端检查与断线

按 GER14–20、GC-A07 和 ED33 验收。Editor 读取逻辑值并发出意图，Runtime 在合法安全点解析当前目标。只有运行时处理器可以临时借用本地反射对象。UI 展示权限、Wire Token 和过去一次成功查询都不能替代本次授权。

| 时点 | Editor 可以确认的事实 | 应采取的动作 |
|---|---|---|
| 本地提交明确未接纳 | 本次请求未进入发送路径 | 明确拒绝，保留用户编辑意图。与远端结果未知分开显示 |
| 远端已接纳但还没进入安全点 | 操作尚无最终执行证据 | 显示待处理。不要提前覆盖已确认的运行时快照 |
| 运行时拒绝 | 已确认本次请求的拒绝原因 | 若目标失效或 Schema 变化，重新定位或刷新，不按名称寻找替代组件 |
| 超时或断开，执行结果未知 | 可能已经执行，也可能尚未执行 | 旧请求结束观察，标明未知，不自动重发，不伪造撤销 |
| 同一 Play 重连 | 连接代已改变，原订阅和请求不能延续 | 重新握手、取得基线、建立订阅。原对象身份须经新基线确认 |
| 启动另一个 Play | 原会话地址一律失效 | 清空旧选择关联与待处理状态，不因新对象同名而转移操作 |

**示例**　远端允许修改某项属性。Editor 提交 5 → 8，Runtime 可能在回复丢失前已完成写入。重连读取到 8 只能说明读取时的当前值，不能单凭数值证明是谁写入。读取到 5 也不能证明从未执行过。若没有可核对的操作记录，保留原请求结果未知，展示新快照。任何再次修改都应针对当前身份与约束重新发起。

应用增量前核对所属会话、订阅与基线。遇到缺口时停止应用依赖该缺口的后续增量，重新取得一致快照后再恢复。旧连接的延迟回复即使 Request ID 相同也不得完成新连接的请求。日志允许按策略丢弃并计数，不能借用日志作为可靠提交凭证。

断线时释放本地观察者与订阅，不把断线、关闭 Debug Window、请求 Stop、进程退出合并成同一状态。断线后是否主动终止仍运行的 Play 进程属于宿主策略，未在此冻结。若进程仍可能使用临时产物，保持必要引用或明确移交。参见[编辑、保存与 Play](editor.md)。
