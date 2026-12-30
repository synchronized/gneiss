<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 第三方软件声明

| 依赖 | 许可证 | 用途与分发边界 |
| --- | --- | --- |
| [CaorsBuild 0.3.0](https://github.com/synchronized/caors-build/tree/v0.3.0) | MIT | 构建期平台探测与依赖管理 |
| [caors-core 0.24.0](https://github.com/synchronized/caors-core/releases/tag/v0.24.0) | MIT | 原生公共类型和运行库，随 Caors 包保留上游及传递依赖声明 |
| [SDL 3.4.10](https://github.com/libsdl-org/SDL/blob/release-3.4.10/LICENSE.txt) | zlib | 仅原生窗口客户端使用，用于窗口与事件处理。使用外部 SDL3 时按所选版本保留许可 |
| [Granit 0.94.0](https://github.com/synchronized/granit/tree/v0.94.0) | MIT | 可选 Vulkan、WebGPU 渲染与计时。源码构建使用其固定的图形依赖，分发时保留对应许可 |
| [cgltf 1.15](https://github.com/jkuhlmann/cgltf/blob/360db1a95480fe102ae9c69b27c5d101167ff5ba/LICENSE) | MIT | 仅宿主资产工具解析 GLB，分发工具时保留上游版权与许可声明 |
| [CLI11 2.7.2](https://github.com/CLIUtils/CLI11/blob/cbd58a3696887b34c70949aef21a71735a0c2ad5/LICENSE) | BSD-3-Clause | Gneiss 资产工具及 Granit 宿主 Shader 编译器解析命令行参数，分发工具时保留 CLI11-LICENSE.txt |
| Granit Shader Toolchain v20260720.160313（DXC、Tint） | 见工具包 DXC-LICENSE.txt 和 Dawn 许可声明 | 本机工具，Tint 校验 WGSL，DXC 仅用于对照。再分发须保留工具包对应许可及第三方声明 |
| [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools/blob/main/LICENSE) | Apache-2.0 | 使用本机 spirv-val 校验产物，不随引擎安装 |
| [Slang](https://github.com/shader-slang/slang/blob/master/LICENSE) | Apache-2.0 WITH LLVM-exception | 宿主 Shader 工具链接 SDK 2026.24.1，Windows 复制其运行库。本机 slangc 用于对照，不随引擎安装 |
| [EnTT 3.15.0](https://github.com/skypjack/entt/tree/v3.15.0) | MIT | ECS 模板实现，随安装包提供头文件 |
| [miniaudio 0.11.26](https://github.com/mackron/miniaudio/tree/0.11.26) | MIT-0 或 Unlicense | 宿主音频导入、可选混音与设备 |
| [miniz 3.1.2](https://github.com/richgel999/miniz/tree/3.1.2) | MIT | 可选资产块 Deflate 压缩 |
| [libuv 1.52.1](https://github.com/libuv/libuv/tree/v1.52.1) | MIT | 可选原生异步文件后端 |

安装时按启用的组件在 `share/licenses/gneiss` 下提供对应许可。分发二进制、工具和源码时保留实际使用的第三方许可及声明。
