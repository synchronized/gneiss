<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 运行时界面与绘制包

[目标设计](README.md) · [输入状态、分配与回放](input.md) · [文本排版与编辑](text.md) · [场景提取与多视图呈现](rendering.md)

控件树、输入焦点与发布给渲染器的绘制数据各有独立寿命。以窗口切换和旧绘制包仍在使用时销毁控件为例核对边界。

## 接入边界

- GI30–31 UI Context 拥有独立 Document Tree，Document 可关联 World 但不必属于 World。同步 instantiate 接受已准备 Snapshot；异步 instantiate_async 加载必要依赖、切换 Owner 域、验证生命周期、构造候选并发布；共享构造流程，视觉资源允许 Placeholder。
- GI32 Capture/Target/Bubble 派发开始固定路径，结构变更延迟提交，待销毁节点逻辑失效，默认行为前重验 Target；禁止递归完整 Update；普通回调不可挂起，异步工作由 Document Scope 启动。UI 路由事件不等于 ECS Event；向 World 提交结构修改使用 Command/Transaction 或安全 Endpoint，ECS 事件经显式发布点。
- GI33 默认显式更新，轻量 Observable 单向及显式验证双向 Binding；不建立完整响应式框架；按稳定身份重新定位，不保存跨帧 Component 地址或 Value Ref，合并 Dirty 通知。
- GI34 UI Draw List 独立拥有命令、图像 Snapshot Lease、Text Layout 与 Clip 数据；Render 不访问 Widget Tree；GPU 退休遵守 GR03。

运行时采用保留模式 UI 和 Yoga，Editor 使用 Dear ImGui。候选接口尚未编译，依赖版本及浏览器行为待验证。

### UI01–09 基础

- UI01–03：Runtime Retained、Editor Immediate，Text 独立；共享资产/输入/渲染设施，不强制共享 Widget 或 Atlas。
- UI04：独立有序 Tree Slot Storage，非 Gameplay ECS；节点 GUID 持久，handle 带 generation 且 Document scoped。
- UI05：Context 管 Document/Canvas；Document 独立树与交互状态，Canvas 管目标、DPI、坐标；首版一个 Document 一个 Canvas。
- UI06：通用节点数据 + typed erased Widget Ops；Panel/Label/Image/Button/Checkbox/Slider/Progress/Scroll/Text Input；第三方插件延后。
- UI07：Yoga Flexbox，方向、grow/shrink、align/justify、padding/margin/gap、百分比、absolute；Text Measure 同步，不等待 IO。
- UI08：typed style（layout/background/border/text/visibility/opacity），默认→Theme→Class→local→animation；不做完整 CSS。
- UI09：Style/Layout/Paint/Transform dirty 分离，布局向必要祖先传播，正确性优先。

### UI10–13 绘制

Paint 支持矩形、圆角、边框、图片、nine slice、文本、线、clip。ui_painter fill_rect/draw_image/draw_text/push_clip/pop_clip。Draw List 独立拥有 commands/images/text layout snapshots，无节点借用；Render 集成生成顶点索引与 batch，仅合并相邻兼容 pipeline/texture/sampler/clip/blend，保持透明顺序。Painter 顺序按树与局部 layer；矩形 clip 交集映射 scissor，复杂/旋转裁剪延后，不以 AABB 冒充精确裁剪。Screen UI tone mapping 后、present 前；World UI 可参与 HDR/depth。明确 sRGB/linear，premultiplied alpha，禁止重复 gamma；Granit 映射待核验。

### UI14–19 输入

Application 唯一 poll；物理状态总更新，Editor/modal→Runtime UI→Gameplay 逻辑路由，释放不可丢。Hit test 逆绘制序，考虑 clip/visibility/enabled/pointer policy/transform；首版矩形。Capture→Target→Bubble，stop_propagation 与 prevent_default 分离；派发期间结构变更延迟，默认行为前重新验证目标。Focus/hover/pressed/pointer capture 独立，键盘与导航首版共用 focus，tab/方向/显式目标/confirm/cancel；隐藏禁用销毁清理，modal 限制范围。IME composition 独立于 committed text，start/update/commit/cancel；caret rect 转平台坐标，Clipboard、IME 和宿主指针捕获由 Gneiss 平台适配层对接，Granit 只参与图形呈现。Canvas 逻辑单位，constant logical/reference resolution/constant pixel；reference fit/match width/height，独立于场景 render scale。

### UI20–25 资产与行为

UI Document Asset 节点 id/parent/widget_type/name/properties Value/style/明确 sibling order，theme ref；不保存 Yoga、focus、layout、GPU。Document 本身作为 Template，实例独立身份，复用 Value/Patch 不复用 World Prefab Resolver；完整 override/variant 延后。Widget 显式注册 GUID/schema/construct/measure/paint/event/destroy，Meta/Serialization 辅助，不暴露内部状态。显式更新优先，单向 observable binding，双向显式验证/防环/解绑，不缓存 ECS 地址。Lua 使用 Document 范围内的控件代理，订阅同时受文档与脚本实例寿命约束。普通回调不可挂起，异步工作通过 task.spawn 显式启动。文档关闭或脚本换代时解除对应订阅，延迟返回不得写入重绑后的控件。见[Lua 调度、访问与关闭](scripting.md)。Tween/transition 支持 opacity/color/translation/scale/rotation/width/height，视觉优先，布局属性 dirty；默认 Application Time，可选 World Time。

### UI26–32 集成与生命周期

World Space 首版 render-to-texture，场景 quad/material，raycast/UV→局部 hit test；直接几何后续。Virtual List 固定高度，回收重绑/清理状态与订阅，业务 ID 不等于 Widget Handle。UI owner 首版 Game 串行；Yoga 不并发改，Text 栅格任务使用独立安全上下文，Web 单线程不假设存在 Worker，Render 上传/提交。帧：物理输入→必要布局刷新→事件→Gameplay/Script→命令→动画→style/layout/paint→不可变发布。关闭 admission→focus/capture→订阅→任务排空→树销毁→Draw List/GPU 退休；独立包允许树先销毁。Dear ImGui 保留自身 atlas/shaping/draw data，统一输入路由与 Granit；UI Designer 用真实 Runtime Preview Texture。
```cpp
class ui_context {
public:
 result<void> initialize(const ui_config&);
 result<ui_document_handle> create_document();
 result<ui_document_handle> instantiate(const prepared_ui_document&);
 result<void> destroy_document(ui_document_handle);
 void dispatch_event(const ui_input_event&);
 void update(double delta_time);
 void request_stop() noexcept;
 bool drained() const noexcept;
};
```
prepared_ui_document 为已准备输入的候选名称，具体类型待验证；同步 instantiate 不执行 IO 或等待。异步入口遵循 GI30–31。逻辑 gneiss::ui 模块，目录 document/tree/widget/style/layout/paint/canvas/input/event/focus/binding/animation/asset/detail/yoga。核心不依赖 World/Lua/Granit；上层集成 Render/Input/Script。

### 窗口、捕获与控件身份

- Game Window 正在拖动，指针移到另一控件时，合法捕获仍决定目标。窗口失焦、设备断开、捕获丢失或控件失效时，结束对应交互，清理 Pressed、拖动及关联 Trigger。晚到的 Release 不得落到复用槽位的新控件。不能因此清空其他窗口无关的设备状态。
- 事件开始时固定 Capture、Target、Bubble 路径。回调请求销毁目标时立即标记逻辑失效，安全点再变更结构。默认行为前重验 Document 和节点代次。即使节点仍在，虚拟列表从条目 A 重绑到 B 也要核对业务身份，避免把 A 的异步结果写给 B。
- 窗口缩放后先刷新影响命中的布局。Screen UI 从窗口逻辑坐标映射到 Canvas，绘制时另按实际目标尺寸计算 scissor。例：逻辑 800×600，目标 1600×1200，全画布无偏移，点 (100, 50) 对应像素 (200, 100)。三维场景内部 render scale 改为 0.75 不改变这次 UI 命中。IME 插入点按宿主要求换算，不直接套用渲染像素。World UI 使用本次有效的射线命中与 UV。

### Draw List 与字体图集

Document 关闭时先停止接纳，解除焦点、捕获、组合输入和脚本绑定，排空仍访问树的工作。已交付 Draw List 继续持有独立的图像、布局、字体版本和裁剪数据。只保留 Widget Handle 或临时 runs() 视图不能证明数据仍可读。失效目标可以拒绝新绘制，已有录制和提交仍按原寿命收尾。

布局不缓存动态 UV。渲染准备时选择与字体及设备代相容的已发布图集区域，固定本次实际使用的页和区域版本。旧上传晚到先校验目标是否仍有效。若旧命令可能读取同一位置，不能仅靠更新代次就在原地覆盖像素。使用独立安全区域或推迟重用，缺字期间保持布局 advance。旧 Draw List 的 CPU 释放不自动解除命令和 GPU 的保活。

### Native 与 Web 验证

Native 在两个真实窗口检查焦点、捕获、DPI 与 IME。Web 在实际浏览器验证 Canvas 获得或失去焦点、宿主尺寸变化、组合输入、剪贴板成功与拒绝、页面隐藏及恢复。记录实际适配链、权限、事件顺序和未支持能力。没有第二个浏览器窗口时分别测试同页控件切换与页面失焦，不把它记为 Native 双窗口通过。单线程上测量最长整段布局和栅格工作，不能假设后台线程存在。
