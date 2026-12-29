<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Knight 动画采样对照

这是 [AN02](../../../docs/design/animation.md#an02-底层库) 的独立实验工程。它直接读取固定的 GLB，
不修改根工程的依赖、资产导入器或窗口程序。测试用的两个播放上下文和 CPU 线性混合蒙皮
只用于评估采样库。这里没有运行 ECS、GPU 或浏览器。

## 输入

- [ozz-animation](https://github.com/guillaumeblanc/ozz-animation/tree/744eb9d99f606eda849acb0b1204f7a3dc20bca1)
  的 0.17.0 源码，MIT。目录变量 `OZZ` 指向这个提交的源码根。
- Kay Lousberg 的 [Knight.glb](https://github.com/KayKit-Game-Assets/KayKit-Character-Pack-Adventures-1.0/blob/672074b73ba276876a19e8816ecdc5241817ab47/addons/kaykit_character_pack_adventures/Characters/gltf/Knight.glb)，
  KayKit Adventurers 1.0，CC0。配置时校验文件 SHA-256。只处理带皮肤的六个部件，无需贴图。
- 根工程已经缓存的 cgltf 1.15 和 GLM 头文件。若缓存有多个版本，指定与根工程相同的源码目录。

## 运行

在仓库根目录的 VS 2022 开发者 PowerShell 中准备参数。示例使用本地实验目录，按实际位置替换路径。

```powershell
$p = (Resolve-Path build/55probe).Path
$g = (Get-ChildItem vendor/cache/sources/glm -Directory | Select-Object -First 1).FullName
$c = (Get-ChildItem vendor/cache/sources/cgltf -Directory | Select-Object -First 1).FullName
$opts = @("-DOZZ=$p/ozz", "-DKNIGHT=$p/Character-Pack-Adventures/Knight.glb",
          "-DGLM=$g", "-DCGLTF=$c", "-DCMAKE_BUILD_TYPE=Release")
cmake -S tests/integration/animation -B build/55an -G Ninja @opts
cmake --build build/55an --target knight
ctest --test-dir build/55an -V
```

在已经激活 Emscripten 的环境下复用上述参数。CTest 通过工具链指定的 Node 运行 WebAssembly。

```powershell
emcmake cmake -S tests/integration/animation -B build/55anw -G Ninja @opts
cmake --build build/55anw --target knight
ctest --test-dir build/55anw -V
```

## 判读

- 双关节样本检查两段平移、上下文隔离与切换片段。SSE 的近似倒数可能使 `two_joint_x` 略低于 3。
  `Unsupported animation version 6` 是有意向加载入口传入旧版本号，检查旧状态被清空。
  两段真实片段在各自平台用第 7 版归档写入内存后读回。未验证跨平台交换归档。
- 真实样本使用同一份原始 TRS 轨道，参考路径采用双精度线性插值和最短弧球面插值。
  121 个时刻覆盖 Idle、Walking_A、两者混合及两个实例共享 Walking_A 错时循环和倒放。
  绑定姿态与 cgltf 世界矩阵对照，同时核对顶点回到原位。
  `engine_palette_max` 比较[窗口使用的引擎采样器](../../../engine/src/function/animation/sampling.cpp)
  与独立展开 ozz 局部姿态后计算的蒙皮矩阵，取最大列向量差。另测非法父索引、输出长度和非有限时间。
- `local_max` 取平移、缩放和同半球四元数的最大向量差，`palette_max` 为蒙皮矩阵最大列向量差。
  `vertex_max` 是全部顶点与参考结果的最大距离，`separation` 是共享片段的两个实例间最大顶点距离。
  二者都使用模型单位。阈值只适用于此样本。
- 单独进入构建目录运行 `.\knight.exe --bench` 或 `node knight.js --bench`。
  每条路径预热 1200 次，再循环采样 Walking_A 20000 次，包含读取全部关节四元数的校验和。
  计时不含导入、片段构建、混合、矩阵生成和蒙皮。参考路径与 ozz 的精度和插值算法不同。
  `archive_bytes` 是片段归档长度，`runtime_bytes` 由库报告。Web 实验会嵌入 GLB，
  两端都链接离线构建工具，程序文件大小不能用来估算引擎运行时增量。
