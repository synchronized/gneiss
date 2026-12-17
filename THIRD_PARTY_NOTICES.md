<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 第三方软件声明

| 依赖 | 许可证 | 用途与分发边界 |
| --- | --- | --- |
| [CaorsBuild 0.1.0](https://github.com/synchronized/caors-build/tree/v0.1.0) | MIT | 构建期平台探测与依赖管理 |
| [caors-core 0.17.0](https://github.com/synchronized/caors-core/releases/tag/v0.17.0) | MIT | 原生公共类型和运行库，随 Caors 包保留上游及传递依赖声明 |
| [Granit 0.76.0](https://github.com/synchronized/granit/tree/v0.76.0) | MIT | 可选 Vulkan、WebGPU 渲染与计时。源码构建使用其固定的图形依赖，分发时保留对应许可 |
| [EnTT 3.15.0](https://github.com/skypjack/entt/tree/v3.15.0) | MIT | ECS 模板实现，随安装包提供头文件 |
| [miniaudio 0.11.26](https://github.com/mackron/miniaudio/tree/0.11.26) | MIT-0 或 Unlicense | 宿主音频导入、可选混音与设备 |
| [miniz 3.1.2](https://github.com/richgel999/miniz/tree/3.1.2) | MIT | 可选资产块 Deflate 压缩 |
| [libuv 1.52.1](https://github.com/libuv/libuv/tree/v1.52.1) | MIT | 可选原生异步文件后端 |

安装时按启用的组件在 `share/licenses/gneiss` 下提供对应许可。分发二进制、工具和源码时保留实际使用的第三方许可及声明。
