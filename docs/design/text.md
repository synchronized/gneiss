<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 文本排版与编辑

[目标设计](README.md) · [输入状态、分配与回放](input.md) · [运行时界面与绘制包](ui.md)

沿输入法组合、提交、粘贴和撤销检查文本边界，区分字节、字素、排版簇与命中位置。

## 接入边界

- GI35–36 Text Layout 保存 Glyph ID/Position/Advance/Cluster/Line Metrics 和字体版本 Lease，不保存 Atlas UV。Font/Shaping/Layout/Raster/Atlas 分层缓存，首版可不单设 Shaping Cache；Key 包含字体版本、字号、语言、方向、Feature、Variation。异步 Raster→Upload→Publish；Glyph Bitmap 到达只更新 Paint，字体替换重新 Layout；Atlas 区域复用须同时满足 CPU 借用、录制及在途 GPU 使用的释放条件。
- GI37 UTF-8 Byte、Code Point、Grapheme、Glyph、Visual Position 分离；IME Composition 为临时状态，Commit 才形成正式编辑和 Undo。ICU4C 优先评估，Web 体积与功能验证前不冻结。

### TX01–04 基础

UTF-8，区分 byte/code point/grapheme/glyph；FreeType 字体与 rasterization，HarfBuzz shaping，Unicode 库负责 grapheme/bidi/line break。Layout 输入 text/font family/size/max width/alignment/wrap，结果拥有数据，size/runs/hit_test/caret_rect；Yoga 同步测量。Glyph key 包含 face/version/glyph ID/size/mode/variation/hinting。首版 grayscale bitmap，SDF/MSDF 后续；GPU region 不提前复用。

### TX05–10 完整契约

- TX05：Font Family 选择 face 与 fallback，按 cluster/script/context，不逐码点孤立选择；可内联 Theme。
- TX06：UTF-8 验证→paragraph→bidi/script→font→shaping→line break/layout→visual runs；换行可能重新 shaping。ICU4C 优先评估，Web 体积过高评估 FriBidi/libunibreak/utf8proc 组合，不自研 Unicode 算法。
- TX07：glyph position=(glyph_id,offset,advance,cluster)，run 含 face/direction；line metrics/baseline/logical range/visual order/caret/selection/ink 与 layout bounds。布局不保存动态 atlas UV；保活字体版本（实施细化）。
- TX08：face/shaping/layout/CPU bitmap/GPU atlas cache 分离，key 含文本、字体版本、字号、宽度、语言、方向、feature；有界 LRU，首版按需拆 shaping cache。
- TX09：request→栅格化执行域→Render allocate/upload→安全发布→解除 CPU、录制和 GPU 使用后退休；固定 1024² R8 pages、CPU 16 MiB、GPU 32 MiB、padding 至少 1 texel 为候选。缺 glyph 用占位但不改 advance；设备 epoch 与 atlas generation 验证（实施细化）。FreeType 可变 face 不未经验证跨线程共享。
- TX10：text_edit_buffer 拥有 UTF-8 string，selection/insert/erase/move_caret/undo/redo；grapheme 删除、logical/visual movement、IME composition、单多行；局部历史与 Editor Document Undo 分离，Rope/Piece Table 延后。

```cpp
class text_layout {
public:
 vec2 size() const noexcept;
 span<const glyph_run> runs() const;
 text_position hit_test(vec2 point) const;
 rect caret_rect(text_position) const;
};
```
单 gneiss::text，font/unicode/shaping/layout/glyph/editing/cache/asset/detail；不依赖 UI/World/Granit。Font Asset 由 Text 提供，Render 集成拥有 GPU atlas；Dear ImGui 不强制共享 atlas 或 shaping。

测试 CJK/RTL/ligature/emoji/组合字符、fallback、换行、光标、缓存版本及 GPU 退休。Unicode 库、ABI、线程及性能未验证。

### IME、粘贴与 Unicode

以窗口 A 的文本框输入“你好”为例。组合更新只改临时展示，不进入正式文本或 Undo。提交时先校验所属窗口、当前编辑会话、Document 和控件身份，再按适配层约定替换有效选区。一次逻辑提交只写入一次，不能同时把按键映射、组合更新和提交文本都插入。取消时移除预编辑内容，保留已提交文本。

切到窗口 B 时先结束 A 的会话。若平台在切换前已明确提交给 A，保留那次提交。若 A 已取消，迟到结果不得插入 B。宿主不能可靠区分事件归属时，必须记录限制并验证实际回调次序，不能把“当前有焦点”当作旧结果的唯一归属依据。异步粘贴还要核对操作发起时的选区与文本修订，无法安全重定位时拒绝或请求重试。权限拒绝不改变正文与历史。

| 操作 | 使用的依据 | 验收样例 |
|---|---|---|
| UTF-8 编辑 | 已验证的字节边界与逻辑选区 | 组合形式的 e + U+0301 按一个字素删除，不残留重音符号 |
| 方向键及选择 | 双向文本的视觉顺序、插入点和逻辑范围映射 | 在中文、阿拉伯文和数字混排中检查双向移动及选区高亮 |
| 字形与回退 | 字体版本、文字系统、上下文、Cluster 映射 | 连字、组合字符及 emoji 序列不能按一个 Glyph 等同一个字符处理 |
| 测量与显示 | 当前布局约束、字体度量与布局版本 | 字形位图晚到只更新 Paint，字体换版或可用宽度变化后重新核对布局 |

Yoga 同步测量只读已准备的字体和布局输入。缺少资源时按声明策略采用可用回退或报告未就绪，不能等待 IO、栅格任务或 GPU 上传。测量期间不得递归触发完整 UI Update。真实文本分段与字形选择沿用已有库选型，具体版本和 Web 体积待核验。
