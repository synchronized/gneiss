<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 第三方源码

依赖用途、版本和许可见[第三方声明](../THIRD_PARTY_NOTICES.md)。子模块以本仓库记录的提交为准，更新时同步核对许可及构建选项。

```sh
git submodule update --init 3rd/entt 3rd/miniaudio 3rd/miniz
```

CaorsBuild、Caors 和可选的 libuv 使用[构建缓存](../docs/guides/building.md#依赖与运行库)。
