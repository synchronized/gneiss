<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 变更日志

## 0.55.0

- [地牢示例](examples/dungeon/README.md)支持同一 World 中的分区预取、装卸、折返取消与按需流送。
  主窗口和低频预览共享网格与纹理，预算不足时保留粗级。
- [骑士示例](examples/knight/README.md)使用固定的 KayKit 样本和 ozz-animation 0.17.0。
  两个实例共享网格，独立采样并批量提交关节矩阵。增加跨区重复运行和 Vulkan、WebGPU 蒙皮对照。
  示例需要额外准备素材，通用 GLB 导入器仍不接受骨骼动画。
- 按图元隐藏退化 UV 对应的切线，保留关节绑定与其他顶点属性。
  默认 Granit 升级至 0.95.0，需重编工具和宿主并重新生成 Shader 归档。

## 0.54.0

- Application 按 World 绑定接收已提交的 ECS 变化。网格提取合并字段写入，记录父级传播和组件重装。
  两槽队列在应用前保留被拒绝的包，断序或收件箱溢出时重建同步基线。共享材质换版保留完整比较。
- [窗口客户端](docs/guides/building.md#运行原生窗口客户端)支持异步拾取。
  窗口验收用独立调试相机生成离屏预览，验证缩放、重建与跨 World 切换。已有场景无需新增相机字段。
- GPU 集成用例覆盖网格与纹理换版的重叠占用、提交后取消、最后绘制退休和浏览器故障排空。
  本版验证设备丢失后的安全退出，未实现自动恢复。
- 当前默认依赖为 Caors 0.24.0 和 Granit 0.93.0。重建后的原生接口和构建目标与 v0.53.0 有变化，需同步重编宿主、工具和运行库。

- 标准 Forward 支持 GLB 双面材质、UV1 和逐槽 [KHR_texture_transform](docs/reference/glb-reimport.md#转换范围)。含新顶点布局或材质字段的包需要新版读取器，已有包仍可读取。
- 通用 AssetC 可用 `--schema-sha256` 校验目标构建提供的项目组件描述。

- Crystals 示例由项目工具导出[持久组件描述](docs/reference/cooking.md#项目组件描述)，再由通用 `gneiss_assetc --schema` 打包。运行宿主仍注册原生组件。

- 标准 Forward 支持[成对省略贴图](docs/reference/cooking.md#标准贴图省略规则)，同一渲染服务按需复用 Granit 中性资源。

- 升级 Granit 至 0.93.0，支持基础色贴图遮罩和跨批次纹理上传。同步重编宿主与工具，重新生成标准 Shader 归档和绘制样本。标准 Forward 支持无切线的四贴图布局，GLB 缩小过滤 9728、9729 可只采样基础级。使用该配置的资产需要新版读取器。
- 资产命令行工具使用 CLI11 2.7.2，支持 `--help`。独立离线构建资产工具也需准备 CLI11。

- [材质采样器](docs/reference/cooking.md#材质联合校验)支持独立缩小、放大、Mip 过滤和 U/V 寻址，兼容旧资产。GLB 省略采样器时默认重复寻址。
- 可按[项目模板](docs/reference/glb-reimport.md#导入标准-pbr-材质)从 GLB 提取不透明、透明混合和遮罩 PBR 材质实例及内嵌图片引用。
- 支持从[同一份 GLB](docs/reference/cooking.md#从一份-glb-构建多个资产)提取多个静态网格与内嵌 PNG，提供持久标识自动匹配和普通 GLB 的[显式重导入确认](docs/reference/glb-reimport.md)。
- 支持[静态 GLB 网格](docs/reference/cooking.md#构建并按块读取网格和纹理)的作者切线和多材质绘制。旧 OBJ 和单槽场景继续可用。
  新增的顶点及分段索引块需新版读取器。离线构建宿主工具需缓存 cgltf。

- 升级至 caors-core 0.24.0。父工程需提供 Caors 0.24.x，并同步重编宿主和插件。[独立组件引用扫描](docs/reference/cooking.md)使用稳定域和目标类型，历史 GUID 字段需从可信源重新导出或显式迁移。
  离线构建 Granit Shader 编译器需额外准备 [CLI11](docs/guides/building.md)。

- 宿主资产工具支持导入 8 位静态 PNG，保留透明度。材质会读取和上传[完整 mip 链](docs/reference/cooking.md#构建并按块读取网格和纹理)。

- OBJ 支持独立的 UV0、法线索引与跨 LOD 接缝。原生窗口客户端可在同一场景绘制纯色、sRGB 基色贴图和完整 PBR 贴图模型。
  旧位置网格保持兼容，新增 `positions_uv0` 与 `positions_uv0_normal` 块需要新版读取器。

- 新增可选的 [SDL3 窗口客户端](docs/guides/building.md#运行原生窗口客户端)，支持场景图实例化、Forward 绘制、窗口缩放与首帧读回。场景可引用独立的网格、材质和环境纹理，材质通过模板关联 Shader 归档。

- 修复[场景覆盖](docs/reference/scene.md#撤销与写回覆盖)在实例身份复用后误写旧模板、查询或撤销旧操作的问题。
  合成预算计入组件和链接的复制成本，内容密集的场景可能更早达到工作量上限。

- [场景覆盖查询](docs/reference/scene.md#查询覆盖与扫描引用)支持复用一次回放生成的只读快照。
  `replay_item` 新增失败属性路径，C++ 消费者需重新编译。存档格式不变。

- [Scene 身份序列覆盖](docs/reference/scene.md#身份序列覆盖)支持按 GUID 插入、移动和删除元素。
  `property_override::replacement` 改为 `action`，原有值替换的聚合初始化与存档编码保持兼容。
  C++ 消费者需重新编译，旧工具无法读取带新操作的文档。

- [场景引用](docs/reference/scene.md)统一使用 `scene::reference_origin` 和 `scene::object_reference`。
  原 `resolve(data, from, scene::origin::document, address)` 调用改为
  `resolve(data, from, document_path, {scene::reference_origin::document, address})`。
  C++ 消费者需重新编译，存档格式不变。

- [Scene / Prefab](docs/reference/scene.md) 完整删除实例子树后可复用实例身份。
  保留嵌套的解除和模板提取支持通过覆盖新增的实例与对象。

- 项目显式登记的资产 Loader 进入[注册代](docs/reference/reflection.md)，操作表与登记类型不符时拒绝启动。
  组件描述 Schema 在发布前导出。注册代布局有变，原生消费者需重新编译。
- Application 支持[原生后台解码与 ECS 作业共享线程池](docs/guides/building.md#运行无窗口宿主)。
  `tick` 在更新 World 前轮询已排队的工作。帧内新增的 World 与等待从下一帧起参与推进。

- 重建根工程提供原生 C++20 接口。使用 `<gneiss/...>` 和 `gneiss::engine`，见[构建与接入](docs/guides/building.md)。旧 API、二进制接口及资产格式不承诺兼容。
- 升级至 CaorsBuild 0.3.0、caors-core 0.20.2 和 Granit 0.88.0。标准 Forward 光照入口的材质移至第 1 组。标准 Shader 归档改用 `standard --target both` 生成，需重新构建双目标样本。移除宿主工具的源码复制和 CMake 改写，改由父工程选择 Granit 组件。宿主 Shader 编译改用 Granit 的 Slang SDK 接口，保留 DXC 和 Slang 经 GLSL 的对照路径。运行库、宿主和插件需要同步重编译。

## 历史查询

已发布内容见 [GitHub Releases](https://github.com/synchronized/gneiss/releases)。查阅对应源码与文档时选择同名 Git 标签。
[旧工程完整基线](https://github.com/synchronized/gneiss/tree/222eb006c35acf5372461f78580702f62aa140ac)保留隔离前的源码、依赖声明、变更日志和历次验收资料。
本地可用 `git show 222eb006:docs/versions/README.md` 查看旧验收索引。
