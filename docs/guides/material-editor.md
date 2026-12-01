<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->
# 编辑材质参数

打开 `examples/editor_demo`，在 Asset Browser 选择 `authored/accent.material.json`，点击 **Edit Material**。
在自己的工程中，先按[作者文件登记流程](../reference/render-asset-formats.md#作者文件的持久身份)登记材质和纹理，再刷新 Asset Browser。

Material Editor 按反射字段展开 `parameters`、`sampling` 和 `textures`。
可以把已登记的 PNG 或 KTX2 从 Asset Browser 拖到纹理槽，也可以输入 GUID 后按 Enter 提交。
清空输入并按 Enter 会把该槽保存为 JSON 的 `null`。有效但尚未登记的 GUID 可以保存，构建时会报告缺失的依赖。
固定数组允许修改元素，不提供增删。alpha_mode、过滤和寻址枚举使用名称下拉框，
值域仍由材质校验约束。非法修改报告错误并保留原值。

在 parameters 或单个 sampling 元素的标题上右键，可执行：

- **Copy Object**：复制带类型 GUID 的对象文本到系统剪贴板，复制后不借用源对象。
- **Paste Object**：仅接受相同类型的文本，完整替换该嵌套对象。
- **Reset Object to Defaults**：恢复该类型默认值；不等同于恢复上次保存值。

整体替换先修改候选副本，完整材质校验成功后记为一次可撤销操作。失败保持当前材质。
这些操作适用于对象成员和固定数组中的对象元素，不用于整个数组或标量。


- **Undo Material / Redo Material**：材质独立历史，不影响场景历史。连续拖动同一字段合并为一次编辑。
- **Save Material**：校验并异步保存；成功后星号消失。保存期间的新修改继续保留星号。
- **Discard Changes**：确认后恢复最后成功保存的描述，并清空该材质历史。

面板聚焦时 Ctrl+S 保存材质，Ctrl+Z 撤销，Ctrl+Shift+Z 重做；文本输入中的编辑由文本控件处理。
关闭面板、退出编辑器或切换材质前，需要先保存或丢弃未保存内容。保存进行中不能丢弃或切换。

保存前会比较文件与加载/上次保存基线，外部修改导致冲突时不会覆盖文件。
可先保留所需修改内容，再丢弃并从 Asset Browser 重新打开最新文件。
当前编辑只作用于描述副本，不直接修改资产缓存，也不提供实时 GPU 预览。
文件成功落盘后，Editor 工作队列构建工程中已登记的材质与纹理。构建失败时可以继续编辑已保存的文件，
上一次成功发布的 Manifest 仍有效。构建成功后，Editor 将材质 GUID 发给 Runtime。
Runtime 的 `cpu_ready` 回执表示材质及其必需纹理已完成 CPU 加载。协议与绘制状态见[Asset 消息](../reference/platform-ipc.md#asset-类型化消息)。

枚举下拉框由 C++ 枚举类型的反射注册提供。例如：

```cpp
meta::registration::enumeration<material_alpha_mode>()
    .value("opaque", material_alpha_mode::opaque)
    .value("mask", material_alpha_mode::mask)
    .value("blend", material_alpha_mode::blend)
    .commit();
```

属性仅使用普通 `.property<&material_parameters::alpha_mode>(...)` 注册，无需重复列出选项。
相同枚举类型共享显示项；未注册选项时使用整数控件。显示项不代替材质业务校验，文件仍保存整数。
