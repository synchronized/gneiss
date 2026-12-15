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

## 旧版复现

[旧构建说明](legacy-building.md)适用于隔离前的基线。需要重现完整工程时执行以下命令，目标路径应为空。

```sh
git worktree add --detach ../gneiss-baseline 222eb006c35acf5372461f78580702f62aa140ac
git -C ../gneiss-baseline submodule update --init --recursive
```

使用该工作树内的构建指南。当前仓库的 [legacy](../../legacy/README.md) 只用于查阅和比对。
