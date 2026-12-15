<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 构建与测试 Gneiss

从仓库根目录运行。准备 CMake 3.23 以上、C++20 编译器和 [Caors 固定版本](../../cmake/dependencies/caors_pin.cmake)。
按[独立核验](../checklists/reconstruction.md#独立核验-caors)校验源码并安装，确保同一安装树含 caors 和 CaorsBuild。
下例使用 PowerShell，CAORS_PREFIX 指向安装前缀。安装包和消费者的工具链、运行库、配置须匹配。

```powershell
cmake -S . -B build/foundation "-Dcaors_DIR=$env:CAORS_PREFIX/lib/cmake/caors" -DCMAKE_BUILD_TYPE=Release -DGNEISS_BUILD_TESTS=ON
cmake --build build/foundation --config Release
ctest --test-dir build/foundation -C Release --output-on-failure --no-tests=error
```

首次验证请使用空构建目录。旧缓存可能引用已隔离的源码和 Granit。顶层默认启用测试，父工程嵌入时默认关闭。
[内部目标](../../engine/CMakeLists.txt)只用于同源码构建，当前不提供安装 SDK、编辑器或图形示例。

## 运行无窗口宿主

顶层构建生成 [gneiss_headless](../../runtime/headless.cpp)。下面以 Windows 多配置生成器为例。单配置生成器的程序位于构建目录下。

```powershell
$exe = "./build/foundation/Release/gneiss_headless.exe"
& $exe
Set-Content -LiteralPath build/foundation/scene.json -Encoding utf8 -Value '{"revision":29}'
& $exe build/foundation/scene.json
```

无参数时使用内置记录。指定文件时读取 UTF-8 JSON，成功打印 World B 接收的版本号并返回 0。
输入包含必填整数 `revision` 和可选网格引用 `geometry`，本轮运行时拒绝未知字段。
无效记录或任务失败返回 1，参数错误或文件不可读返回 2。此入口验证最小记录，未承诺完整场景格式或作者文档回写。

[Application](../../engine/src/function/application/application.hpp) 启动后才提供项目借用。两个 World 共享同一次解码。
A 暂停并取消等待后，B 仍可读取结果。Game 和解码在同一宿主线程分轮执行。
只有 `tick` 推进帧，`poll` 只处理任务。停止后重复调用 `poll` 直到 `stopped`，再销毁宿主。
外部操作必须保活所属注册代。项目及 World 指针不可跨关闭完成点使用。

## 文件读取与挂载

无窗口宿主将场景暴露为 `res://` 下的逻辑文件，输入上限为 16 MiB。默认构建通过宿主的同步文件导入创建内存挂载。
如需异步原生文件读取，使用独立构建目录并显式启用 libuv。首次配置需要访问固定源码归档，或在 `vendor/cache/archives` 提供[匹配摘要的缓存](../../cmake/dependencies/libuv.cmake)。

```powershell
cmake -S . -B build/io-uv "-Dcaors_DIR=$env:CAORS_PREFIX/lib/cmake/caors" -DGNEISS_NATIVE_IO=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/io-uv --config Release
ctest --test-dir build/io-uv -C Release --output-on-failure --no-tests=error
```

原生后端仅用于可信目录，允许操作系统解析符号链接。逻辑路径区分大小写，物理文件按宿主规则查找。
独立循环一次处理一个文件，最多保留 32 个待处理请求。打开时读至 EOF，确认关闭文件后交付不可变内存快照。
后续区间读取共享快照。关闭项目时停止接纳，应用继续推进回调，直至实际请求和循环都已排空。

## 浏览器区间读取

使用已激活的 Emscripten、Ninja、Python 3.10 以上和 Chrome。先为相同工具链构建并安装单线程静态 Caors。
将 CAORS_WEB_PREFIX 设为该安装前缀，CHROME 设为浏览器可执行文件。此专项不需要窗口或 Granit。

```powershell
emcmake cmake -G Ninja -S . -B build/io-web/app "-Dcaors_DIR=$env:CAORS_WEB_PREFIX/lib/cmake/caors" -DCMAKE_BUILD_TYPE=Release
cmake --build build/io-web/app --target gneiss_browser_io
python tests/integration/caors/check_browser.py build/io-web/app --chrome "$env:CHROME"
```

[测试服务](../../tests/integration/caors/check_browser.py)仅绑定本机回环地址。浏览器按轮推进 Caors 执行器，使用同源响应检查 URL 编码、区间、强 ETag、超限拒绝和取消。
[浏览器传输](../../engine/src/function/io/browser.cpp)仅供单线程主循环使用。清单必须指定文件大小和强 ETag。
跨源 HTTPS 部署须允许 Range 和 If-Match 请求并暴露 Content-Range、ETag、Content-Encoding，禁止重定向和压缩变换。
只接受与请求匹配的 206 响应。上限针对应用实际接收的正文，浏览器内部网络缓冲不在 Wasm 预算中。
挂载与传输能力可独立验证，完整 Web 宿主调度和发布平台仍按 051 单独验收。

## 旧版复现

[旧构建说明](legacy-building.md)适用于隔离前的基线。需要重现完整工程时执行以下命令，目标路径应为空。

```sh
git worktree add --detach ../gneiss-baseline 222eb006c35acf5372461f78580702f62aa140ac
git -C ../gneiss-baseline submodule update --init --recursive
```

使用该工作树内的构建指南。当前仓库的 [legacy](../../legacy/README.md) 只用于查阅和比对。
