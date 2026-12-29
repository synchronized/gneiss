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

## 数据和边界

- [转换脚本](prepare.py)核对原文件摘要，仅处理固定样本的六个蒙皮部件。按同一顺序生成
  静态 GLB、逐顶点绑定和两个片段的关键帧。静态 GLB 使用随仓库提交的身份表和现有分包流程。
  武器、头盔等刚性附件未纳入。通用 GLB 导入器仍拒绝含皮肤或动画的源文件。
- [宿主工具](bake.cpp)生成第 7 版 ozz 归档，片段和绑定只在构建期生成并编入样例。
  更换 ozz 版本后从源文件重建。这个路径不支持加载外部动画归档、关节重排或热换骨架。
- [引擎采样器](../../engine/src/function/animation/sampling.cpp)按父先子后生成模型空间矩阵。
  [示例播放器](player.cpp)在 CPU 计算蒙皮位置和法线，每帧上传两份顶点流。
  渲染服务核对组件和网格安装代，按实体使用变形结果，静态网格继续共享。
  这条路径有逐帧上传成本，尚未覆盖顶点着色器蒙皮、根运动和分区穿越。
- [ozz-animation](https://github.com/guillaumeblanc/ozz-animation/blob/744eb9d99f606eda849acb0b1204f7a3dc20bca1/LICENSE.md)
  使用 MIT 许可。相比自行维护采样和压缩代码，采用该库需要维护归档版本兼容和重建流程。
  库类型限于内部实现，默认构建不获取此依赖。分发含该库的程序时须附带其版权与许可声明。
