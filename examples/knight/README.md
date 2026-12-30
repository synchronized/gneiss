<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 双骑士动画窗口

两个角色共享一张网格、同一套材质、骨架绑定和动画片段，分别持有采样缓存。
左侧先播放一个周期的 `Idle`，随后转为 `Walking_A`。右侧从行走片段的四分之一周期开始。
两者原地播放，按 Esc 退出。

## 运行

按[构建指南](../../docs/guides/building.md#运行原生窗口客户端)配置带资产工具和测试的原生窗口构建。
需要 Python 3.10 或更高版本和 [KayKit Adventurers 1.0 的 Knight.glb](https://github.com/KayKit-Game-Assets/KayKit-Character-Pack-Adventures-1.0/blob/672074b73ba276876a19e8816ecdc5241817ab47/addons/kaykit_character_pack_adventures/Characters/gltf/Knight.glb)。
模型由 Kay Lousberg 创作，按 CC0 提供，内含贴图。将文件路径传给 CMake。示例沿用本机实验目录。

```powershell
$knight = (Resolve-Path build/55probe/Character-Pack-Adventures/Knight.glb).Path
cmake -S . -B build/window "-DGNEISS_KNIGHT_SOURCE=$knight"
cmake --build build/window --target gneiss_knight_run
```

首次配置会通过 Caors 获取固定的 [ozz-animation 0.17.0](../../cmake/dependencies/ozz.cmake)。
使用离线构建前先准备归档缓存。参数保存在构建目录中，后续可只执行最后一条命令。
想关闭样例时，用 `-DGNEISS_KNIGHT_SOURCE=` 重新配置。单独构建内部采样库可启用
`GNEISS_ANIMATION=ON`，不需要窗口、模型或离线片段构建工具。

## 验收

```powershell
cmake --build build/window --target gneiss_client gneiss_knight_data
ctest --test-dir build/window -R '^gneiss_knight_window$' -V
```

测试以 1/24 秒步长采样 48 帧，读回窗口颜色，检查左右半屏有差异且都在持续变化。
提前关闭窗口会失败。输出 `KNIGHT_OK` 表示窗口验收通过。
另见[原生与 WebAssembly 数值对照](../../tests/integration/animation/README.md)。

## 双区往返

在同一构建目录中执行以下命令。

```powershell
cmake --build build/window --target gneiss_journey_run
ctest --test-dir build/window -R '^gneiss_journey_window$' -V
```

`--journey` 使用 20 个分包，按[地牢路线](../dungeon/README.md)切换分区。
两个实例来自同一份单人预制体，各自拥有实体组和采样缓存。它们沿固定路径行走，
右侧领先四分之一周期。每成功呈现一步，动画时间增加 1/24 秒。主视图跟随左侧角色，
低频预览在第 40 步和第 126 步起跟随右侧角色取景，复用该帧已经上传的变形结果。
角色贴图独立于地牢图集的 Mip 预算。路线驱动位移，未使用动画根运动。

| 步数 | 预期模型数 | 网格数 | 事件 |
| --- | ---: | ---: | --- |
| 0 | 25 | 6 | A 区和两个角色 |
| 20 | 48 | 8 | B 区进入，两个区域共享三种几何 |
| 115 | 25 | 6 | A 区卸载，两个角色继续行走 |
| 125 | 48 | 8 | 重新进入 A 区 |
| 190 | 48 | 8 | 关闭预览 |
| 220、240 | 24 | 6 | B 区和右侧角色卸载，左侧继续绘制 |

程序核对采样点的快照数量、网格共享和逐实例变形身份。完整返回并退出后输出
`JOURNEY_OK`。原有双骑士窗口仍使用直接包含两个模型的单个预制体。

## 重复穿越与蒙皮对照

用同一 World 连续运行三轮。每轮返回 A 后卸载第二个骑士，关闭低频预览。
下一轮保持第一个骑士和常驻场景，重建另一个实例与预览。最后带未取回的拾取请求解绑并排空。

```powershell
cmake --build build/window --target gneiss_journey_stress
```

每轮记录 241 次成功呈现的帧处理时间（不含主动限帧等待）、资源逻辑峰值、暂存后备及末帧在途字节。
`physical=unknown` 表示设备未提供物理占用。用同一步的对象、网格与字节数比较各轮。

按[绘制样本构建步骤](../../docs/guides/building.md)准备 `GNEISS_SHADER_CASES`。
先在启用测试的原生窗口工程生成骑士输入，再把同一个目录传给原生和 Web 构建。

```powershell
cmake --build build/window --target knight_gpu_inputs
$cases = "-DGNEISS_KNIGHT_CASES=$PWD/build/window/examples/knight/generated"
cmake -S . -B build/window $cases
cmake --build build/window --target gneiss_gpu_test
ctest --test-dir build/window -R '^gneiss_gpu_test$' -V
# 在已激活 Emscripten 的环境中，复用已配置的 Web 工程。
cmake -S . -B build/web $cases
cmake --build build/web --target gneiss_gpu_test
python tests/integration/rendering/check_browser.py build/web --chrome "C:/Program Files/Google/Chrome/Application/chrome.exe" --shaders --shader-asset --knight
```

对照使用同一份原生行走姿态。CPU 逐顶点变形和 GPU 蒙皮分别绘制到 64×64 目标。
检查颜色、遮挡和投影阴影，并在提交前换用另一姿态，复核旧画面及其拾取命中。
任一 RGB 通道相差超过 2 计入差异。三角形不允许差异，骑士轮廓允许最多 4 个像素的栅格化差异。
这里通过画面验证深度测试，未单独读回深度缓冲。浏览器运行离屏对照，完整跨区路线使用原生窗口。

## 数据和边界

- [转换脚本](prepare.py)核对原文件摘要，仅处理固定样本的六个蒙皮部件。按同一顺序生成
  静态 GLB、逐顶点绑定和两个片段的关键帧。静态 GLB 使用随仓库提交的身份表和现有分包流程。
  武器、头盔等刚性附件未纳入。通用 GLB 导入器仍拒绝含皮肤或动画的源文件。
- [宿主工具](bake.cpp)生成第 7 版 ozz 归档，片段和绑定只在构建期生成并编入样例。
  更换 ozz 版本后从源文件重建。这个路径不支持加载外部动画归档或热换骨架。
- [关节表](assets/joints.json)为固定样本的 41 个关节分配 GUID，顺序为父先子后。
  [布局解析](layout.py)按唯一名称匹配源节点，重新排列轨道、逆绑定矩阵和顶点关节索引。
  保留表中已有 GUID。片段和网格的布局签名包含有序 GUID、父索引和逆绑定矩阵，
  混用不相容的生成文件时编译失败。入口仍核对完整 GLB 摘要，不能直接替换其他模型。
  运行 `ctest --test-dir build/window -R '^gneiss_knight_layout$' -V` 验证顺序变化及不兼容输入。
- [引擎采样器](../../engine/src/function/animation/sampling.cpp)按父先子后生成模型空间矩阵。
  [示例播放器](player.cpp)将模型矩阵右乘逆绑定矩阵，按每个关节影响的顶点半径估计保守包围球。
  顶点与四关节权重在网格准备时上传一次，两个实例共享。每帧批量提交在场角色的姿态，每个实例 41 个矩阵，
  由 Granit 标准顶点着色器蒙皮。渲染服务校验组件和网格安装代，旧快照保留旧矩阵。
  当前只接入单级角色网格。同一网格内只对缺失切线的图元隐藏切线属性，保留蒙皮和其他顶点属性。
  CPU 数值对照见[采样实验](../../tests/integration/animation/README.md)。
- [ozz-animation](https://github.com/guillaumeblanc/ozz-animation/blob/744eb9d99f606eda849acb0b1204f7a3dc20bca1/LICENSE.md)
  使用 MIT 许可。相比自行维护采样和压缩代码，采用该库需要维护归档版本兼容和重建流程。
  库类型限于内部实现，默认构建不获取此依赖。分发含该库的程序时须附带其版权与许可声明。
