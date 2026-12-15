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

## 窗口与呈现 GWP01–44

- GWP01–08 Gneiss Platform 管理应用窗口，主要后端为 SDL3。Granit GPU Core 不依赖窗口模块或 SDL3。示例可自建宿主。Caors 窗口能力待审计，不能据此决定迁移。
- GWP09–16 窗口与原生 Surface 后端分开，支持外部窗口。来源指明平台类型，SDL3 适配可选。优先验证 Instance 创建 Surface 的路径，创建实例与选设备时检查呈现扩展和兼容性。
- GWP17–21 Surface 默认借用窗口。关闭前停止相关呈现并处理在途工作，单窗关闭保留共享设备。模拟外部窗口提前失效，验证停止提交及安全清理。
- GWP22–29 [输入](input.md)归 Gneiss，区分物理键、逻辑键、文本和输入法预编辑。只转换必要的类型化平台事件。平台回调不能直接修改 World，平台与 ECS 事件分开交付。
- GWP30–32 窗口逻辑尺寸、呈现像素尺寸和内部渲染分辨率独立。交换链按呈现尺寸配置。
- GWP33–37 宿主推进主循环与关闭。Web 不阻塞等待窗口或 GPU。无设备验收无需窗口系统。
- GWP38–44 ImGui 平台与渲染后端分离，复用平台适配，渲染集成可选。多视口窗口由宿主管理。旧窗口后端退役不要求等价兼容，示例依赖留在示例中。按声明的平台实际验收。

## 消费方验证

- Native 核验 Vulkan，浏览器核验 WebGPU。Headless 单独验证，在缺少 GPU SDK 和窗口库时启动。
- 用两个独立窗口验证尺寸与呈现结果。让其中一个暂停、重建或关闭，检查另一个窗口仍能推进。
- 区分上传请求、提交接受、实际完成与资源退休。让旧视图仍持有上一版资源，再触发换版和关闭，检查最后使用的凭证。
- 记录 Granit 的实际解析提交、构建选项、后端、设备和外部消费者结果。未核实的能力单列，上游接口名称以交接版本为准。
