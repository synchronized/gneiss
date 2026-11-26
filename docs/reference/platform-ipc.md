<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 平台 IPC

`gneiss_ipc` 提供 `gneiss::ipc` 单连接回环 TCP 传输。入口为
`gneiss/engine/function/ipc/transport.hpp` 与 `envelope.hpp`。
帧头保持 24 字节网络字节序，域为非零 uint16 编号；平台不解释业务域。

## 调用顺序

宿主创建 transport，server 调用 start_server 并取得 endpoint，client 调用 start_client。
连接完成后 send；所属线程调用 drain_events 消费完成队列。stop 停止并收尾，析构兜底关闭。
生命周期操作仍由调用方外部同步，不在 I/O 线程执行场景或编辑器操作。

构造第三参数 message_classifier 为可选无状态 noexcept 函数，返回 true 表示可丢弃消息。
未提供时所有消息均按普通消息处理。函数可在发送与接收线程调用，不得解析并修改业务对象。
可丢弃发送不占最后四分之一（至多 16 项）配额；接收满时普通消息优先替换可丢弃消息。
容量耗尽仍可能拒绝或丢弃，保留丢弃计数，不承诺无限可靠排队。

## 宿主协议

`gneiss_protocol` 提供 domains.hpp 中的业务编号和 is_discardable 策略；实际 Editor/Runtime
会话安装此策略以维持日志背压行为。分类来自本地，不接受对端优先级声明。
`protocol::dispatcher` 直接拥有域规则及处理器，负责握手、方向、版本和负载上限检查。
域处理器及上下文须活到分发结束；Router 不再单独维护注册表与动态分发器。

统计负载通过反射 JSON 编解码，字段名称保持不变。Runtime 启动时通过 `create_engine_registry(protocol::register_types)` 发布宿主表。
Editor 的离线作者功能仍使用默认表，启动时通过 `initialize_meta(protocol::register_types)` 发布同一进程内共用的表。
两端各自将本地句柄交给应用和 IPC 会话。路由、握手和检视快照分块都使用会话的表。
`protocol/payload.hpp` 的 `encode_payload(registry, value, limit)` 与 `decode_payload<T>(registry, bytes, limit)`
返回带序列化诊断的 result。解码前检查大小并构造独立候选；业务层验证成功后才更新输出。
编码大小检查发生在 JSON 生成后，并非内存分配预算。统计域上限为 64 KiB，仍验证
session_id 和 sequence 非零。Control v2 的状态通知同样使用反射 JSON，例如 `{"state":4}` 表示 paused，状态字段必填，
域负载上限为 1 KiB。暂停、恢复、停止请求和 ready 通知仍使用空负载；请求操作与关联 ID
来自帧头，不在负载中重复。状态冲突使用既有协议错误反馈，状态改变通过通知返回 Editor。
Control v1 不兼容该格式，同版本宿主须配对使用。Scene v2 的加载/取消请求直接保存 `session/revision/uri`，不再借用 Asset 请求；
进度保存嵌套 `source`、枚举名称 `phase`、进度字段与可选 `budget`。负载上限仍为 16 KiB。
终态响应、取消和清理补报语义不变。其余域尚未迁移。反射消息迁移进度见
[PLAN-120](../plans/PLAN-120-ipc-protocol-boundaries.md)。

## Scene 类型化调用

`protocol/message.hpp` 的消息描述统一负载类型、域、操作、kind、发送方、负载上限及数据校验。
Scene 提供 `scene_load`、`scene_cancel`、`scene_progress`、`scene_result`；域操作方向表由这些
描述生成。同一 load 操作的 request 和 response 使用不同描述，分别绑定处理器。

```cpp
auto envelope = protocol::encode(registry, scene_load, request, request_id);
if (!envelope)
  return envelope.error().error;
return transport.send(*envelope);
```

Runtime 通过 `router.bind(scene_load, handler)` 注册处理器，签名为
`error(runtime_command_context&, protocol::request_context, ipc_scene_request)`。
路由先校验握手、协商版本和方向，再解码独立候选并验证数据，成功后才调用业务处理器。
处理器仅借用当前上下文；可将请求移动到现有命令队列，队满仍返回 not_ready。
绑定与分发须在所属线程串行执行；处理器捕获的借用对象须活到解绑或 Router 销毁。

操作路由直接传递 Context，不保存 pending_context；dispatcher 的 validate 只校验规则，
dispatch 保留原域回调方式供未迁移消费者使用。协议规则表与业务处理器表仍分离，
不是所有域都已完成类型化绑定。原 Scene 四个 encode/decode 包装已移除。
编解码入口保留序列化诊断；现有 dispatch_outcome 的处理失败仍只携带 error。

## Asset 类型化消息

Asset v6 使用 `asset_reload`、`asset_resync`、`asset_cancel`、`asset_reload_result`、
`asset_resync_result`、`asset_progress` 六个消息描述；方向表由描述生成。
Runtime 类型化处理器接收已校验的请求，不读取 envelope。每类命令的队列上限仍为 8 条。
请求上限 1024 项、结果上限 256 项，继续检查资源分组、重复 URI、进度范围和部分成功语义。
取消仅传 session_id/revision，大小上限 256 字节；其他消息上限 256 KiB。

作者材质单项请求使用 `type="material"`、非空 `asset_id` 与空 URI。Runtime 从已发布的 loose 索引按 GUID 加载。
成功的回执为 `cpu_ready`，逐项结果保留同一 GUID，`applied=false`。构建与加载错误分别由 Editor 和 Runtime 报告。
现有场景和派生渲染资产继续以 URI 定位，其中旧渲染材质使用 `type="render_material"`。
结果 items 包含资产身份、有符号错误码 operation 和渲染或结构变更标记 applied。
枚举 type/status 按注册名称编码，error 通过字段 getter/setter 转换；不增加专用 JSON 编码器。
preparing/uploading 只允许作为进度事件，其他有效状态作为结果响应；can_cancel 仅允许 preparing。
取消不占用原请求响应，终态仍回到原 request_id。v5 与 v6 不兼容，同版本宿主需配套升级。
旧 Asset 编解码函数及宿主转发发送包装已移除。

## 消息与业务入口的职责

- 消息描述负责负载类型、帧身份、方向、大小上限及负载自身的合法性；字段编解码交给反射。
- 域规则负责版本协商和允许的操作，由消息描述生成操作规则，避免手写第二份方向定义。
- Router 负责校验与解码后调用处理器；处理器负责当前运行状态、排队与业务执行。
- Session 负责连接、请求 ID 和发送，不拥有场景或资产操作的执行状态。

Editor 的场景发送使用 `send_scene_load(request)` 和 `send_scene_cancel(request)`。
加载分配请求 ID，取消是事件，不分配新的响应身份。Runtime 场景通知仍根据终态及原请求 ID
选择响应或事件，以保留清理补报；调用者无需再次决定帧 kind。

资产发送保留批次的 reload/resync operation：它来自待处理批次，执行结果须回应同一种操作。
Runtime 资产通知另允许 progress 事件。这里的 operation 有业务来源和响应关联用途；不为了
消除参数增加逐层同义转发接口。Scene/Asset 共用消息编解码和路由机制，各自保留业务校验。

## Property 类型化消息

Property v2 使用 `property_write` 和 `property_result` 描述。外层字段与 value 均走反射 JSON，
Runtime 处理器接收校验后的写入对象，将帧头 request_id 恢复为业务 command_id；Editor 接收
结果时同样恢复。command_id 不注册为序列化字段，也不在正文重复保存。Session 拒绝超过
32 位范围的业务命令 ID，零值由通用帧校验拒绝。

请求保持 session_id、object_id、generation、type_id、field_id、expected_revision 和 value。
结果包含 session_id、code、revision、message、value；v2 在失败结果中也要求 value 字段，
现有业务发送空值。只有成功结果的 value 是权威规范值，且必须非空并携带非零修订号。
域上限 64 KiB、消息文本上限 1 KiB、顶层字符串属性上限 16 KiB；不是递归内存分配预算。
GUID 的文本解析使用通用序列化规则，不再额外要求输入文本与重新格式化后的字符串逐字相同。

对象存在性、实际 generation 与 expected_revision 冲突、字段可写性由 Runtime 属性编辑器
检查；消息校验只验证身份字段及负载约束。写入队列仍最多 32 条，队满返回关联原请求的
not_ready 结果，不阻塞停止命令。对象值按既有反射规则传输独立数据，不跨进程共享引用。
旧 Property 编解码函数及仅转发的发送包装已删除。v1/v2 不兼容，同版本宿主须配套升级。

## Log 类型化记录

Log v2 的负载是反射 JSON 的 runtime_log_record，由 `log_record` 消息描述负责发送方向、
事件 kind、零请求 ID、16 KiB 上限及记录版本检查。域规则由同一描述生成。负载直接包含
version、severity、sequence、timestamp_ns、thread_id、context、source、category、message、
result；不再包含 stdout 的前缀和行结束符。result 通过字段 getter/setter 转为有符号错误码。

Runtime 发送适配器把 logging::record_view 的借用文本复制到协议记录，在当前调用中编码成
信封；队列只持有编码字节，不保留日志视图。Editor 解码得到独立记录，直接交给控制台，
继续按会话、source、sequence 去重。日志可丢弃策略仍由本地分类器决定。

stdout 是独立的文本通道，继续支持 `@gneiss-log-v2 ` 前缀、分块拼行、截断和普通文本回退，
用于 IPC 尚未可用时的输出。其手写文本编解码本轮未迁移，也不调用需要 Meta 初始化的 IPC
编码入口。IPC 与 stdout 汇入相同控制台去重路径，但不再互相包裹编码结果。
Log v1/v2 的 IPC 负载不兼容，须使用配套 Editor/Runtime；stdout 行协议版本未改变。

## Inspection 批次反射

Inspection v3 按内存结构编码 stamp、is_full、chunk_index、chunk_count、changes。change 包含
枚举名称 type、id 和 node；remove 也写出 node，但业务只使用 id。节点变换存入 local_transform，
GUID 使用通用格式，nil 写作 null；组件集合直接递归反射，保留多态类型和集合身份校验。
不再把组件 JSON 片段插入手写 DOM。v2/v3 不兼容，同版本宿主需配套升级。

inspection_snapshot 描述快照事件及方向，反射先生成独立候选，再检查会话、序号、分片范围、
重复对象 ID、parent 身份完整性、upsert 的节点 ID 一致性及 Prefab 来源约束。真正的父子引用、
跨片顺序和镜像应用仍由接收侧维护。编码与解码都拒绝批次内重复 ID。

单片上限仍为 64 KiB，每批最多 8192 项，接收 chunk_count 上限 4096，发送最多 128 片。
发送统一使用 `encode_inspection_snapshot(registry, batch)`，返回带诊断的信封列表 result；输入必须是
完整逻辑批次（chunk_index=0、chunk_count=1）。先校验整个批次，再按编码字节数拆分，
重复 ID 即使会落在不同分片也拒绝。只有编码成功但超过字节上限时才尝试分片；序列化失败
直接保留诊断。单项过大、片数超限和非法批次返回 invalid_argument，不伪装为 out_of_memory。
编码全部成功后才返回帧列表，Runtime 随后加入现有待发送队列，保留队列背压。

接收使用 `protocol::decode(registry, inspection_snapshot, envelope)`。旧字节分片入口、带 v2 后缀的
信封包装和 Runtime 纯转发源文件已删除。单片 payload 编解码仍供协议边界测试使用。
resync 继续使用空负载，不为形式统一增加 JSON 对象。

## Session 类型化消息

Session v2 的 Hello、心跳、协议错误和关闭通知使用反射 JSON。消息描述分别为
session_hello/session_accepted、session_ping/session_pong、session_editor_error/
session_runtime_error 和 session_shutdown；域方向规则由这些描述生成。
Runtime 的心跳处理直接解码请求并编码响应，不再经过单独的心跳转发源文件。

Hello 请求包含 token 与 domains，响应也包含这两个字段，但 token 必须为空字符串，
不得回传认证令牌。域能力的 domain/version 必须非零、domain 不重复，最多 32 项；
请求令牌非空且最多 256 字节。认证仍比较预期令牌，协商仍取双方支持域的版本最小值。
心跳保留 uint64 nonce，错误包含 code/message，关闭通知包含 exit_code。
Session 负载上限为 64 KiB，错误文本上限为 16 KiB。超时跟踪与请求关联语义不变。

宿主在握手前通过 initialize_meta(protocol::register_types) 完成注册。发送方向和握手状态
仍由路由及会话层检查，反射不代替认证。Hello 响应从省略 token 改为显式空字符串，
v1/v2 不兼容，需要配套升级宿主。

Session 收发统一使用 protocol::encode/decode 和对应消息描述，已移除八个旧编解码入口，
以及 Hello、关闭、协议错误和 Editor 心跳的纯转发文件。调用方明确选择请求或响应描述，
不再传 response 布尔值。Runtime 只接受关联请求 ID 为 1 的 session_accepted，并继续验证
返回域和版本没有超出请求范围；Editor 仅在认证、协商与响应发送成功后进入已认证状态。
会话状态、超时和业务事件转换仍由各自宿主拥有，不移入通用编解码层。

## stdout 日志边界

stdout 行协议独立于 Meta 注册和 IPC 握手，保留专用文本编解码、前缀识别、版本分类、
截断和普通文本回退。独立 runtime_log_protocol 测试在没有 initialize_meta 的情况下验证它。
当前生产 Runtime 的 main 先 initialize_meta，再在 application 安装日志 sink；不能将
“生产 sink 在 Meta 初始化前安装”描述为当前行为。保留独立实现的理由是避免将日志文本
通道的调用契约绑定到反射注册生命周期，而不是当前宿主缺少初始化。

## Statistics 类型化消息

统计收发使用 statistics_snapshot，域规则从同一描述生成。Session ID 与 sequence 非零，
负载最多 64 KiB，解码得到独立候选；Editor 成功后才发布统计事件。字段和 Statistics v1
格式不变。四个旧负载/信封编解码入口及 Runtime 纯转发源文件已删除。

## Control 状态通知与空负载消息

control_state_changed 描述状态通知的域、操作、事件种类、Runtime 发送方向、1 KiB 上限
和状态范围；实际编解码与域规则共用该描述。Control v2 格式不变。Runtime 在会话和命令
上下文中直接编码，Editor 解码成功后才生成 runtime_state_event。旧状态 codec、纯转发
源文件和不再使用的 Editor event_decode 模板已删除。

ready、pause、resume、stop 和 Inspection resync 没有业务负载，继续使用帧头和空负载
校验，不生成 JSON。处理器仍负责暂停冲突、停止及请求重同步等业务动作。所有有数据的
IPC 消息均通过反射产生独立候选；Editor 保留域路由到业务事件的适配，Runtime 保留
操作路由到命令处理器的绑定。域规则与处理器表职责不同，不要求合成一个全局注册表。
