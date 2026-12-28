<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Gneiss

Gneiss 是重建中的 C++20 游戏引擎。当前可在无窗口宿主中运行 World、ECS 和场景，构建和加载资产。默认构建无需 Granit 或 GPU SDK。可选的[原生窗口客户端](docs/guides/building.md#运行原生窗口客户端)可从场景分包加载网格并用 Vulkan 呈现。

从[构建指南](docs/guides/building.md)准备工具链和子模块。Windows 使用 Clang 和 Ninja 时，在仓库根目录执行以下命令。

```powershell
git submodule update --init 3rd/entt 3rd/miniaudio
cmake --preset windows-clang-debug
cmake --build --preset windows-clang-debug
ctest --preset windows-clang-debug
```

- [文档中心](docs/README.md) · [原生接口](engine/include/gneiss/) · [引擎测试](tests/engine/)
- [目标设计](docs/design/README.md) · [工程规范与验收](docs/engineering/README.md)
- [变更日志](CHANGELOG.md) · [MIT 许可证](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md)
