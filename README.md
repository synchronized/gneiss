# Gneiss

Gneiss 是处于重建阶段的 C++20 游戏引擎。当前根工程提供[无窗口宿主](docs/guides/building.md#运行无窗口宿主)、基础能力和测试。
从[构建指南](docs/guides/building.md)开始，使用固定版本的 Caors 安装包。无需 Granit、窗口系统或 GPU SDK。

- [原生 C++20 接口](engine/include/gneiss/)、[当前实现](engine/src/)、[领域测试](tests/engine/)与[集成入口](tests/integration/caors/)用于验证独立能力。
- [文档中心](docs/README.md)收录[目标设计](docs/design/README.md)和[验收清单](docs/checklists/reconstruction.md)。
- [旧工程](legacy/README.md)保留原引擎、工具、编辑器、示例、素材、测试、构建和手动工作流。根工程不加载这些文件。

旧版完整基线为 `222eb006c35acf5372461f78580702f62aa140ac`。需要重现旧版时，在独立工作树检出该提交并按当时的指南初始化子模块。
现行目录中仍按原路径保留第三方子模块与许可证。旧版 preset、安装包和工作流不适用于新根工程。

[MIT 许可证](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md) · [版本归档](docs/versions/README.md)
