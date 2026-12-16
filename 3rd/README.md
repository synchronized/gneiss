<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 第三方依赖

可选性能采集另通过 FetchContent 获取 Tracy；锁定版本、许可证、替代方案和安装影响见
[ADR-060](../docs/decisions/ADR-060-optional-cpu-profiler.md)。默认构建不获取该依赖。

本目录保存 Gneiss 可复现构建所需的第三方源码。除 Gneiss 自己的 CMake 包装外，不直接修改上游
源码。

| 依赖 | 版本 | 来源 | 许可证 | 用途 |
| --- | --- | --- | --- | --- |
| EnTT | 3.15.0 | <https://github.com/skypjack/entt/tree/v3.15.0> | MIT | 内部 ECS 存储与查询 |
| yyjson | 0.12.0 | <https://github.com/ibireme/yyjson/tree/0.12.0> | MIT | 内部 JSON 读写与错误定位 |
| libspng | 0.7.4 | <https://github.com/randy408/libspng/tree/v0.7.4> | BSD-2-Clause | PNG 内存解码 |
| miniz | 3.1.2 | <https://github.com/richgel999/miniz/tree/3.1.2> | MIT | PNG 与可选资产块 Deflate 编解码 |

工具构建还会通过 CMake FetchContent 下载以下锁定依赖，不写入本目录，也不进入 Runtime 或安装
package：

| 依赖 | 版本/提交 | 许可证 | 用途 |
| --- | --- | --- | --- |
| fastgltf | v0.9.0 / `0d1b67a28c4950ea2deb796702006dcbe31e02b3` | MIT | glTF 2.0/GLB 离线解析 |
| simdjson | 3.12.3（fastgltf 随附） | Apache-2.0 | fastgltf 的 JSON 解析实现 |
| MikkTSpace | `3e895b49d05ea07e4c2133156cfa94369e19e409` | Zlib | 导入工具生成与法线烘焙兼容的切线空间 |

MikkTSpace 来源为 <https://github.com/mmikk/MikkTSpace>，仅由离线导入工具私有静态链接，不进入
Runtime、公共头文件或安装 SDK 的链接接口。源码保留原许可证，不修改上游代码。
替代方案是自写切线算法，但无法保证与作者工具烘焙约定一致；因此优先使用 glTF 推荐的标准实现。

第三方源码通过 Git submodule 锁定。首次检出仓库后执行：

```sh
git submodule update --init --recursive
```

EnTT 只作为 Gneiss 内部实现依赖，不进入公共头文件、C ABI、持久化场景格式或稳定类型标识。
编辑器、反射和序列化由未来的 Gneiss Schema 层提供。

yyjson 固定构建为内部静态库，不安装、不传播其头文件，也不决定 Gneiss 的公共 Schema 类型。

旧版 PNG 解码使用 libspng 和 miniz。新构建默认不链接二者。[可选资产块压缩](../docs/guides/building.md#可选的独立块压缩)
复用已锁定的 miniz 3.1.2，避免再引入系统 zlib。仅在启用时构建内部静态库，单独构建播放器时不编译压缩器。
第三方头文件和编译定义均不进入普通公共接口，不新增公共 ABI。

## miniaudio

[上游 0.11.26](https://github.com/mackron/miniaudio/tree/877ea4a7c2601c7b0f2a44e83dfac42e6470fea6)
由 Git 子模块固定，采用上游 LICENSE 的第二项 MIT No Attribution（MIT-0）。
[宿主工具](../tools/asset/CMakeLists.txt)和可选的离线混音私有链接[同一静态库](../cmake/dependencies/miniaudio.cmake)，默认关闭设备和线程。启用原生播放选项时打开设备和线程并链接平台线程与动态加载库。引擎、资源管理、编码与 MP3/FLAC 仍关闭。
沿用音频目标设计选定的库，复用 PCM 转换。单独引入 dr_wav 也能解码 WAV，但会额外维护一份依赖。
播放器默认只读取构建后的块。启用离线音频后使用 miniaudio 的浮点混音函数。公共 ABI 不暴露第三方类型、头文件或宏。
