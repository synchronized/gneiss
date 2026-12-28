<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 输入状态、分配与回放

[目标设计](README.md) · [运行时界面与绘制包](ui.md) · [固定步与跨域姿态](simulation.md)

区分设备实际状态、事件路由和动作状态。界面接管输入时，已经激活的游戏动作需要有明确的取消结果。

## 接入边界

- GI27–29 Input：Physical State 始终更新；Application Router 按 Editor/Modal、Runtime UI、Gameplay 顺序路由。Routed State 与 Action State 独立；失去权限时取消已激活 Action/Trigger，恢复时同步持续轴而不伪造 Pressed/Tap。Frame/Fixed Tick 各有消费状态；无 Tick 时保留边沿，下一实际 Tick 消费一次；按 World/Player 隔离。Replay 记录逻辑 Action。`try_get<T>(player, action)` 区分未激活、不存在、失效 Player、类型不符。

### IN01–IN02 边界

逻辑 gneiss::input 模块/namespace，仅 Base/Core/Math；Gneiss 宿主通过 SDL3 或目标平台适配接收原始事件，Application 组织路由。Physical → Routed → Logical Action → Gameplay Command（最后一步归业务）。物理状态可供诊断和重绑定读取，普通 Gameplay 不以此绕过路由；不依赖 World/ECS/Asset/Meta/Serialization/Granit。上层负责注册和加载。
### IN03–IN05 Action、Binding、Modifier、Trigger

```cpp
template<class T> struct input_action_id { guid id; };
template<class T> struct input_action_state { T value{}, previous_value{}; bool active=false, pressed=false, released=false; };
```
Button bool、Axis1D float、Axis2D vec2、Axis3D vec3；GUID 持久，运行时紧凑索引。pressed/released 可同帧同时 true，不能仅由最终值推导。Direct、Axis Composite、Vector2 Composite、Chord 用数据 variant；Button OR，轴绝对值最大、向量长度最大，平局稳定顺序；增量单独累计。Modifier Scale/Negate/Dead Zone/Normalize/Swizzle/Clamp；Trigger Threshold/Press/Release/Hold/Tap，配置与每玩家每 Binding 状态分离。第一版内置，不建插件体系。Normalize 对数字组合限制长度，零向量安全；具体 trigger 组合及脉冲语义待测试冻结。
### IN06 Context

优先级集合而非 LIFO stack；同优先级稳定激活顺序。player_input.activate_context(id,priority) -> context_handle，deactivate_context(handle)，get(action)。Passthrough 或 Consume 匹配物理输入；Binding consume 可配置。禁用清理 trigger 和 active，避免卡键。消费只影响逻辑路由，不阻止物理状态更新。
### IN07–IN09 所有权、设备与快照

Application 拥有 Input System，World 注入只读快照。设备/玩家 basic_handle 非持久；重连不保证同 handle；一个玩家多个设备，设备默认独占 Gameplay Player，Editor 可观察。断开/失焦清理状态。事件 variant：connected/disconnected/button/axis/pointer_motion/scroll/focus；IME/text/drop 交 UI。API 草案：
```cpp
class input_system { public:
 input_player_handle create_player();
 void destroy_player(input_player_handle);
 result<void> assign_device(input_player_handle,input_device_handle);
 void unassign_device(input_player_handle,input_device_handle);
 void push_event(const input_event&);
 void update(std::chrono::duration<double>);
 input_snapshot snapshot() const;
};
class input_snapshot { public:
 uint64_t frame_index() const noexcept;
 // 查询返回值需区分 GI27–29 各种结果，错误载体待核验。
 template<class T> auto try_get(input_player_handle, input_action_id<T>) const;
};
```
单写者，整份不可变共享紧凑数组快照，复制安全并行读；不覆盖仍被持有存储。未激活、不存在、Player 已失效和类型不符必须可区分。上例只画出帧入口，固定步快照还须标明所属 World 消费域及实际步号，不能只凭 frame_index 区分。
### IN10 Mapping 资产

集中 Mapping，不为每 Action 建资产。Action/Context/Binding GUID 稳定，名称显示用。
```cpp
struct input_action_definition { guid id; string name; input_value_type type; };
struct input_binding_definition { guid id, action; input_binding_source source; vector<input_modifier> modifiers; vector<input_trigger> triggers; bool consume=false; };
struct input_context_definition { guid id; string name; vector<input_binding_definition> bindings; };
struct input_mapping_data { vector<input_action_definition> actions; vector<input_context_definition> contexts; };
```
Meta/Serialization 上层集成；schema version，引用验证，重复 GUID 拒绝。用户覆盖按 Binding GUID 替换 source/禁用/恢复默认，不修改资产；失效保留报告，不按名称猜测。
### IN11 路由与 Tick

Application 统一 poll，先更新物理状态，再按窗口/focus/capture 路由 Editor UI、Gizmo、Camera 或 Gameplay。即使 UI 消费 release 仍更新物理状态。Frame Snapshot 与 Fixed Tick Snapshot 独立消费域；边沿及 delta 分配给下一个实际 Tick，零 Tick 保留，多个 Tick 不重复，持续状态可重复读。读取不消费；同一 Gameplay 行为明确属于一种更新域。暂停/停止/切换路由清理积压。第一版不做时间戳重采样。多 World 的待分配输入应按消费域隔离，具体 API 待 Application 集成测试。
### IN12 Replay 与实施

原始事件用于 Binding 测试；逻辑 Action Snapshot 优先用于 Gameplay Replay，记录 tick、Action GUID、值类型、格式版本，不用运行时索引；不承诺全游戏确定性。目录 input_system/event/device/player/snapshot/action/binding/context/mapping/modifier/trigger/detail。暂缓自定义插件、Combo、网络协议、触觉、完整触摸。IN01–12 已确认方向，实际 SDL3 和浏览器适配、焦点交接及事件顺序待验证。

### IN13 UI 路由

Application 统一物理更新与逻辑路由，Editor/modal、Runtime UI、Gameplay；release/focus loss 不丢。Pointer capture/focus/IME composition 与 committed text 分离，UI 使用逻辑坐标；Input 不依赖 UI。

### 从宿主到一次固定步

宿主在应用层统一收集事件，保留窗口、设备、指针及实际接收顺序。先更新物理状态，再按窗口、捕获、焦点和模态范围路由。Editor 与 Runtime 各自处理本进程的事件。Granit Surface 不轮询键鼠。UI 消费 Release 时仍要清理物理状态，已被撤销的 Gameplay 动作只做取消收尾，不能把此次释放当作一次有效 Tap。

| 数据 | 无固定步的宿主帧 | 随后同帧运行两步 |
|---|---|---|
| Frame 输入 | 本帧读者可立即读取，不清空 Fixed 待处理数据 | 不因两次固定步再次派发帧行为 |
| 持续状态 | 更新当前按住状态和绝对轴值 | 两步均可读取适用的持续状态 |
| 按下、释放 | 为每个有权消费的 World / Player 保留发生标记 | 第一步取得此前积累的标记，第二步没有重复边沿 |
| 相对移动和滚轮 | 在相同输入单位和适用路由内累计 | 第一步取得累计值，第二步为零 |

例如按下发生在零步帧，释放发生在下一帧的第一步之前。该步的 pressed 与 released 可同时为真，最终按住状态为假。多个 System 读取同一份不可变快照得到相同结果。分配发生在创建实际步快照时，不由第一个调用查询的 System 消费。一个动作对应的同一业务效果只选择 Frame 或 Fixed 一个执行入口。

两个有权接收相同输入的 World 分别推进。A 已执行一步时，零步的 B 仍有自己的待处理输入。暂停、停止、切换玩家归属或撤销对应路由时清理受影响范围的旧积压。恢复持续轴不产生伪造的 Pressed。暂停与某一帧因时间不足而零步须分开处理。

**尚待确定的边界**　两个布尔标记只能表达区间内是否发生过按下和释放。连续两次快速点击与一次点击可能落到相同摘要。若玩法需要逐次计数或顺序，建议只对这些动作保留有界的有序记录，并明确溢出和 Replay 规则。该建议未改变首版通用 Action 状态，也未引入时间戳重采样。
