<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Granit 消费与交接

[目标设计](README.md) · [场景提取与多视图呈现](rendering.md) · [平台、构建与安装消费](platform-build.md)

这里只定义 Gneiss 需要从 Granit 获得的行为。按场景、视图、上传和最后使用分别提供消费证据，不能用上游内部测试替代。

## GRI01–16 渲染接入边界

- GRI01: Gneiss Rendering 作为 Granit 领域集成层
- GRI02: Render Service 由 Application 或渲染宿主拥有
- GRI03: World Core 不依赖 GPU
- GRI04: 首版每个渲染 World 对应一个 Granit Scene
- GRI05: Scene Instance 不直接对应 Render Scene
- GRI06: Entity 与 Render Object 不强制一一对应
- GRI07: 普通 Gameplay System 不直接操作 Granit
- GRI08: Render Extraction 消费一致的已提交 World 状态
- GRI09: Sync Packet 拥有数据，不借用 ECS
- GRI10: 增量同步失效时执行明确的 Full Resync
- GRI11: Scene Sync 与普通 Frame Request 背压策略分离
- GRI12: CPU Asset 与 GPU Asset 生命周期分离
- GRI13: Camera、View、Target 分离
- GRI14: Render Thread 可选，执行域契约必须保持
- GRI15: Physics Interpolation 仅影响渲染姿态
- GRI16: Picking 返回后重新验证领域身份

每个绑定 epoch 内可靠有序 delta；失效后完整候选验证再发布新 epoch。GPU cache 按固定资产版本与 representation，设备作用域独立；CPU 借用结束后可释放帧快照。提交记录独立保活本次实际使用的资源，直至使用安全结束。视觉插值子树一致，不写回模拟。

## 消费方验证

- Native 核验 Vulkan，浏览器核验 WebGPU。Headless 单独验证，在缺少 GPU SDK 和窗口库时启动。
- 用两个独立窗口验证尺寸与呈现结果。让其中一个暂停、重建或关闭，检查另一个窗口仍能推进。
- 区分上传请求、提交接受、实际完成与资源退休。让旧视图仍持有上一版资源，再触发换版和关闭，检查最后使用的凭证。
- 记录 Granit 的实际解析提交、构建选项、后端、设备和外部消费者结果。未核实的能力单列，上游接口名称以交接版本为准。
