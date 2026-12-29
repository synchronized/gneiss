<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 离线构建资产

原生顶层构建默认包含 [资产构建库](../../tools/asset/src/cook.h) 和 [命令行工具](../../tools/assetc/command.cpp)。
用 `-DGNEISS_BUILD_ASSET_TOOLS=OFF` 排除两者。父工程嵌入时默认关闭，交叉编译不构建宿主工具。
[独立消费者](../../cmake/testing/fixtures/asset_tools_consumer/CMakeLists.txt) 演示通过仓内目标复用构建库。

启用资产工具和 `GNEISS_BUILD_SHADER_TOOLS` 后，通用 `gneiss_assetc` 可用
`--slang <spirv-val> <tint>` 构建 Shader、模板和材质，不要求窗口宿主。
`gneiss_client_assetc` 额外注册客户端组件，可直接打包，也可单独导出组件描述。

## 项目组件描述

在同一项目构建中，先运行注册了项目类型的工具，再把标准输出的 UTF-8 JSON 交给通用工具。
[Crystals 构建脚本](../../examples/crystals/cook.cmake) 先从可信导出进程的输出计算摘要，再将文件和预期摘要传给打包工具。
以下命令假定工具在 PATH 中，场景已有配套的 `.meta`，输出目录尚不存在。

```sh
gneiss_client_assetc --export-schema > project.json
gneiss_assetc --schema project.json 1 1 msgpack output level.json
```

导出文件按逻辑组件 ID 保存持久组件的描述图，最多 16 MiB。只接受来自可信项目构建的文件。
调用方负责与运行宿主配对。工具不从场景自动发现目标描述，也不验证文件签名或项目版本。
通过 `--schema-sha256 <64 位十六进制摘要>` 可锁定目标构建提供的文件字节，文件内容不符时在解析前拒绝。省略该参数时信任指定文件。两种路径都在发布前复核该文件的内容摘要。组件描述不随包部署，运行时仍须注册原生组件。

通用工具仅在打包时接受 `--schema`。内置组件仍走原生校验，禁止覆盖已有类型。
展开场景和 Prefab 时校验组件值、引用和链接。缺少描述、扫描失败或需要未提供的迁移时拒绝发布。
未传此选项时沿用原生加载器。独立描述不能执行项目自定义的原生恢复逻辑。

`scene::migrate_document` 可用独立的 `scene::manifest` 和迁移规则校验、迁移组件记录及属性覆盖。
迁移规则由 C++ 调用方提供。导出文件不携带迁移代码或编辑器元数据。

`scene::scan_component_references` 接收展开图和可信目标 `scene::manifest`，无需加载项目代码。
Caors 0.24 的 `schema_reference` 保留稳定引用域和目标类型，值仍存为 GUID。
[场景扫描测试](../../tests/engine/scene/scene_instance.cpp) 对照同值的普通 GUID 和资产引用，
验证独立扫描只报告非空引用、组件地址和字段路径。缺少描述、遇到不透明数据或链接无效时整体失败。
旧 Schema 中的普通 GUID 不会自动升级为引用。含这类字段的历史文档应从可信源重新导出或显式迁移。

构建库的 `scene_source` 和 `prefab_source` 将上述作者文档合成为独立构建输入。
缓存指纹包含展开后的内容，已展开模板无需作为运行时依赖随包发布。
命令行用 `--init-scene level.json` 和 `--init-prefab unit.json` 初始化已展开的自描述 JSON，
两者均由 `scene::encode` 和 Caors JSON 编码器生成。随后可混合输入普通打包命令。
`--init-scene` 也接受由 `scene::capture_document` 和 `scene::encode` 保存的场景作者文档。
实例的 `source` 填 Prefab 资产 GUID，例如[导入 GLB](glb-reimport.md#从静态-glb-生成-prefab) 后
`.meta` 中 `glb.prefab.*` 行末的 GUID。每个实例使用独立实例 GUID，局部覆盖通过模板内的对象和组件实例 GUID 定位。

`--init-prefab` 也接受 `document_kind::prefab` 作者文档。Variant 的 `base` 和嵌套实例的
`source` 均引用模板资产 GUID。打包时将场景、派生模板、嵌套模板以及基础 GLB 或已展开的
Prefab JSON 列入同一次命令，文件顺序不限。工具先迁移同批模板，再按每份作者文档实际
访问的模板展开。基础模板和嵌套来源的 GUID 与内容摘要计入合成指纹，GLB 模板使用导入后
的模板 JSON 计算摘要。仅用于展开的模板不会成为场景的运行时加载依赖。
工具先迁移场景文档，再展开各实例并应用覆盖。缺少模板、重复身份或覆盖目标失效会阻止发布。
展开冲突会报告场景 GUID。缺失模板时可按来源 GUID 查找输入，实例属性覆盖失效时可按
模板、实例、对象、组件 GUID 和属性路径定位原条目。对同批 GLB 的网格，工具还会在展开后
核对材质槽数。数量不符时报告网格 GUID、所需和实际槽数并停止打包。
该检查覆盖作者场景和作者模板，其他网格仍需运行时核对。
重新导入后保留原场景文档即可重建。运行时加载展开结果，无需重新解析作者文档。
派生覆盖失效时按来源 GUID 和条目 GUID 定位作者文档。独立工具识别内置变换和网格组件，项目组件需使用带相应注册代的工具。

以下 PowerShell 命令在新的工作目录中运行。输入为 UTF-8 无 BOM 的场景 JSON，目标编号与正版本号由调用者指定。

```powershell
$assetc = (Resolve-Path build/foundation/tools/assetc/Release/gneiss_assetc.exe).Path
$work = New-Item -ItemType Directory -Path ("build/scene-" + [guid]::NewGuid())
$scene = Join-Path $work.FullName "scene.json"
[IO.File]::WriteAllText($scene, '{"revision":29}')
& $assetc --init $scene
& $assetc 7 1 msgpack (Join-Path $work.FullName "build-1") $scene
```

- 首次显式初始化产生 `scene.json.meta`，随源文件提交和移动。日常构建只读已有身份，拒绝缺失、重复、未完成提交或未知映射。
  [身份处理](../../tools/asset/src/identity.cpp) 通过稳定局部键保留资产 GUID，删除的键保留墓碑，不按路径、顺序或内容自动分配旧身份。
  通常每份输入只有一个活动键。[多资产 GLB](#从一份-glb-构建多个资产) 使用同一来源下的多个活动键。
- 在本地单写者窗口初始化或更新身份。若中断留下 `.meta.pending`，使用 `& $assetc --recover $scene`。
  仅当旧内容匹配时继续替换，若新内容已就位则清理日志。遇到其他内容保留现场。仅覆盖进程中断，不保证断电持久性或跨进程互斥。
- 支持 `json` 和 `msgpack`，可以连续给出多个场景、物理材质、网格、纹理和音频路径。单源上限 16 MiB，输入合计 128 MiB，包上限 256 MiB。
  保存到新目录，输出每项 GNLA、`loose.gnix`、`packed.gnix`、`assets.gnpk` 与 `manifest.txt`。
  先写入同级临时目录并回读校验，复核输入和身份文件后再改名。已有输出目录不覆盖，失败可能留下 `.cook-*` 临时目录。
- 清单首行为 `GNBUILD1`，第二行为 Loose 索引摘要，第三行依次为包长度、前部索引长度、前部索引摘要和整包摘要。
  在可信渠道传递清单，按[开包流程](assets.md#打开和切换资产包)加载。打包索引由包头中的摘要校验。
- 复用同一个 Cooker 可命中内存缓存，键包含源内容与身份、目标、导入和编译设置、规范化依赖声明、工具实现与 Caors 固定提交。
  结果仍经运行时读取器校验。调用 `collect()` 回收无人引用的缓存项。当前无跨进程磁盘缓存、并行调度或 GPU 资源构建。
  构建按必需依赖的拓扑序推进。对于同时声明 `required` 和 `pinned` 的边，父项缓存键保守地包含子项的传递指纹。
  子项变化可能触发父项重建，即使父项输出的字节保持不变。实时绑定和身份引用不传播子项内容变化。
  普通网格引用只保留 GUID。库调用方可另外声明类型化依赖，必需依赖须在同次构建内构成无环闭包。

## Shader 分包

[Shader 宿主工具](../guides/building.md#slang-归档与模块依赖)的 `--package` 模式接受一份带身份文件的
Slang 源码，使用目标编号 0 和 MessagePack 描述符。它复用通用 Cooker 和输出目录发布逻辑，
每个资产生成一个从 0 编号的 `part-N.gnpk`，整组生成 `assets.gnms` 和清单末行的 `GNMS1` 记录。关闭 `GNEISS_BUILD_SHADER_TOOLS` 时，`gneiss_assetc` 无需 Shader 工具链。

在构建库中，用 `kind::shader` 标记根源码，在构造 Cooker 时传入生成计划的回调。
[Slang 计划](../../tools/shader/program.cpp)以宿主提供的模块表为快照。每次查询缓存前重新分析，
无特性时只保留实际读取的源码。有特性时保留完整候选模块表，避免遗漏仅在特定宏值下读取的文件。Granit 的计划指纹覆盖依赖路径、内容和缺失查询、入口、目标和 Slang 版本。
它和现有的源身份、配方、固定依赖指纹共同决定能否复用产物。共享源码不进入运行时资产依赖表。

Cooker 未命中时，按计划顺序用 Granit 的 `compile_batch` 编译所选变体。
宿主可向 `plan_slang` 传入共享的 `program_cache`，跨会话复用时须提供有效的验证工具修订。独立 CLI 调用之间不共享缓存。宿主更换验证工具或策略时，
须更新 `validation_tools::revision` 或重建 Cooker。未提供计划、依赖缺失、编译失败或返回空数据时整批失败。
命令行发布前复核根源码、材质和模板文档、身份文件及全部声明模块；构建期间保持这些文件不变。

运行时通过 `asset::ref<shader_archive>` 获取描述符。块 1 是 `shader_library`，解码长度须等于描述符的
`bytes`。媒体层的 `asset::load_shader_archive` 按该快照读取块。渲染层接收归档字节和资产 GUID，
核验归档并按 Shader 身份、局部 Program 键与变体选择字节精确查询当前后端的程序，省略键时使用 `default`。普通资产加载只检查描述布局
和块完整性，成功取得描述符不代表已创建 GPU 管线。

## 自定义光照绘制

[光照样例](../../tests/tools/shader/lighting.slang)通过 `#include "gneiss/lighting.slangh"` 调用
`gneiss_lighting`。该路径和 `granit/standard/slang/effects.slangh` 由宿主工具内置，项目模块不能覆盖。
函数在线性空间复用 Granit 的 BRDF、直射光和间接光计算。调用方提供辐照度、环境贴图采样层级、
BRDF 积分系数和阴影坐标，并负责生成阴影图。比较结果只影响直射光。

渲染服务的 `prepare_lighting` 校验设备能力和反射，在片元组 0 的绑定 0 至 4 依次使用二维数组、
Cube、深度图、线性采样器和小于等于比较采样器。调用方保持输入纹理有效，轮询请求取得绑定并用于绘制。
这是自定义 Pass 的接口，普通材质的二维纹理参数范围保持不变。

## 材质联合校验

[逻辑数据](../../engine/include/gneiss/resource/media/material.h)区分模板和材质。模板引用 Shader 和 Program，
每个参数有模板内唯一的 GUID、可选公开名、目标字段和数值默认值。材质引用模板，只保存按 GUID 设置的覆盖。
重排参数或改公开名不会改变覆盖。显式设置默认值仍保留覆盖，删除该键后才重新继承模板值。

宿主通过 `compile_slang_program` 取得带双目标反射的程序，再调用
[`resolve_material`](../../tools/shader/material.h) 检查模板身份、程序、参数及覆盖。
两个目标的数值布局均由 Granit 的 `resolve_material_layout` 校验。Gneiss 负责参数 GUID 和覆盖关系。
同一编译结果可检查多个候选，返回完整有效值或诊断，不修改原始输入。
每个绘制项选择一个 Shader 及其中的图形程序变体，使用唯一的片元 Uniform 块和有限的 `float`、`caors::vec4`。
同一片元组还可绑定最多 16 张二维纹理和 16 个非比较采样器，实际数量受目标布局限制。它们各有独立参数 GUID，
`field` 指向目标反射中的资源名，两个目标都必须匹配名称和资源类别。
两种目标都要精确匹配字段名、类型和形状。多张纹理可在 Shader 中使用同一个采样器。

作者文档不指定物理绑定。Cooker 按名称匹配资源，把两个目标的绑定号写入 AF05 每个绘制项的 `bindings` 映射值的
`spirv` 和 `wgsl` 字段，随参数 GUID 保存。两个字段必须成对且覆盖所有资源，同一绘制项和目标内不可重复。
运行时按当前目标读取绑定号并核对组、类型与完整性。旧产物没有映射时只允许每类唯一的绑定。
旧读取器不能读取含新字段的产物，升级时应同步更新客户端和 Cooker。

[材质编解码](../../engine/include/gneiss/resource/media/material_io.h)以 Caors 带类型的 JSON 为源文档，
Cooker 可输出 JSON 或 MessagePack。当前实现以根记录类型区分格式，尚未覆盖面剔除配置和跨组资源。

| 文档 | 根记录类型 | 字段 |
| --- | --- | --- |
| AF05 模板 | `507a9d4d-9917-4ae5-a437-77a203408590` | `shader` 资产 GUID、`passes` 位置序列、`parameters` 带 GUID 的有序序列 |
| AF06 材质 | `16929372-a038-4afd-84de-4d0eef3b4dd5` | `template` 资产 GUID、`overrides` 参数 GUID 到数值的映射，可选 `alpha` |

AF06 的 `alpha` 为 uint64，省略表示不透明，1 表示遮罩，2 表示透明混合。非默认模式只用于标准 Forward，
须使用默认绘制状态。`sides` 为 uint64，省略时沿用原绘制状态，1 表示单面，2 表示双面。
可选 `coordinates` 以贴图参数 GUID 为键，值依次为坐标集编号（uint64）、偏移 XY、缩放 XY 和弧度旋转（五个 float32）。
未指定的槽使用 UV0 和单位变换。旧读取器不能读取带新增字段的实例。[GLB 转换范围](glb-reimport.md#转换范围)列出贴图限制。

`passes` 包含 1 至 256 个绘制项，每项记录非空的 `usage` 和 `program`，可用 `shader` 指定另一个 Shader，省略时引用模板默认 Shader。
绘制项可用 `features` 映射提供材质离线选择，键为 Feature GUID，值为 32 位无符号逻辑整数。
[Shader 导入设置](../guides/building.md)声明允许值、默认值和消费程序。Cook 补齐默认值，拒绝缺少必填值、
未消费的维度和域外值，按选中程序的双目标反射校验材质。声明变化参与 Shader 构建指纹，并通过固定依赖使模板重新校验。
`selection` 只由 Cook 从 Granit 生成，随绘制项保存。运行时使用它查归档，未命中直接失败。
无维度绘制项省略两个字段。

需要实例选择变体时，在绘制项的 `featureParameters` 映射中指定 Feature GUID 到标量参数 GUID 的关联。
同一个 Feature 不能同时提供固定值和参数关联。参数可以只用于选择，也可以同时映射到 Shader 字段。
模板默认值和实例覆盖都必须是有限、非负、无小数部分的 `float`，且逻辑整数须在声明域内。
例如 Mode 的默认参数为 `0.f`、某个实例覆盖为 `1.f`，两者分别选择 Mode 0 和 Mode 1。

Cook 按 Feature GUID 顺序收集每个绘制项的完整参数组合，始终包含继承全部默认值的组合。
每个组合都验证双目标反射，同一绘制项要求资源绑定映射一致。带关联的绘制项用 Cook 生成的
`selections` 表替代单个 `selection`，每行保存有序的 `values` 和 Granit 生成的 `key`。
运行时按实例实际值精确查表，未收录的组合不能绘制。新增组合需要重新打包。
模板的组合集合与 Shader 的保留集合分别参与缓存判断，多个模板共享 Shader 时仍可独立更新选择表。

同一程序可以重复出现。旧版根字段 `program` 读作用途为 `default` 的单项，新写入统一使用 `passes`。
`select(usage)` 仅在唯一匹配时返回位置，`select(usage, pass_selection::ordered)` 保留所有匹配位置与顺序。
位置只在该模板快照中有效。调用方按所选位置逐项调用 `read_material`，不同用途由调用方调度。
绘制项可选的 `state` 记录控制颜色管线，缺失时禁用深度比较、关闭深度写入并替换颜色。
非默认状态必须完整保存以下三个字段。

| 字段 | 存档类型 | 取值 |
| --- | --- | --- |
| `depth` | uint64 | 0 禁用，1 永不通过，2 小于，3 等于，4 小于等于，5 大于，6 不等，7 大于等于，8 始终通过 |
| `writeDepth` | bool | 只有启用比较且替换颜色时才允许写入 |
| `blend` | uint64 | 0 替换，1 直通源色叠加，2 预乘源色叠加 |

`state` 还可包含 `raster` 记录。省略时不剔除、逆时针为正面、深度偏移为零。提供时须写全五个字段。

| 字段 | 存档类型 | 取值 |
| --- | --- | --- |
| `cull` | uint64 | 0 不剔除，1 剔除正面，2 剔除背面 |
| `front` | uint64 | 0 逆时针，1 顺时针 |
| `constant` | int64 | int32 范围内的常量深度偏移 |
| `slope` | float | 有限的斜率因子 |
| `clamp` | float | 有限的偏移钳制值，非零要求设备支持 |

任一偏移字段非零时须启用深度比较。旧读取器只接受三字段状态，使用新字段时须同步升级运行时。
编解码、Cooker 与运行时共用状态校验。发布的材质同时保活绑定和所选状态，创建管线时调用
`published_material::configure`。启用比较时，渲染宿主须提供匹配的 `depth32_float` 附件并按绘制顺序决定清除或保留。
预乘混合要求片元程序提供预乘颜色。状态本身不负责透明物体排序。

每项独立检查两个目标的反射。不同项可具有不同字段名、参数子集和物理绑定号。
旧产物在参数上保存的绑定会读入各绘制项。新产物要求同步更新客户端。

模板有 1 至 4096 个参数，参数记录含 `initial` 和可选的 `field`、`name`。覆盖最多 4096 项。
公共 `field` 作用于全部绘制项。没有公共字段的参数通过绘制项的 `fields` 映射从参数 GUID 关联到目标名称。
每项中一个参数只映射到一个目标。局部映射不能替换公共字段，未知 GUID、重复目标和未使用参数均拒绝。
当前只处理平坦字段，尚未展开嵌套根或将一个参数分发到同一项的多个目标。
默认值和覆盖均使用标签域 `a53d4efa-e03c-4721-b829-0fb8708aad94`，标签 1 表示 float32，
标签 2 表示按位置排列的四个 float32。标签 3 保存非空纹理资产 GUID，标签 4 保存 uint64 过滤配置，
1 为最近邻，2 为线性。读取标签 4 时，缩小、放大和 Mip 均使用该过滤方式，U/V 均为边缘钳制。
标签 5 按位置保存五个 uint64，依次为缩小、放大、Mip 过滤及 U、V 寻址。过滤取值同标签 4，
寻址 1 为边缘钳制，2 为重复，3 为镜像重复。可用标签 4 表达的组合仍写标签 4，旧读取器无法读取标签 5。
标签 6 沿用标签 5 的字段顺序，表示仅采样基础级，Mip 过滤须为最近邻。旧读取器不能读取标签 6。
未知标签、非法过滤或寻址值、非有限值、重复字段路径或重复公开名均拒绝。

`gneiss_shader_cook` 在分包模式下按引用扫描材质、模板和 Shader，自动建立同一目标上的必需固定依赖，
模板按实际选择固定各 Shader 和默认纹理，材质固定显式覆盖的纹理。同一文档对同一纹理只建立一次依赖。采样器配置内联保存。
发布前校验覆盖与模板及双目标反射。只改覆盖时，同一 Cooker 可复用模板和程序产物。
[加载入口](../../engine/include/gneiss/resource/media/residency.h) `asset::load_material` 返回同一依赖链上的材质、模板、Shader 和有效纹理快照，
从 Shader 快照读取块 1 获取程序库。参数 GUID 不产生资产依赖。
已有材质快照时，用 `asset::resolve_material(snapshot)` 同步取得该版本固定的依赖组合。
它不重新加载资产。空快照返回 `invalid`，缺少固定依赖或覆盖不兼容时返回 `decode`。
内部 `material_watch` 在异步读取完成后核对发布序号，丢弃被新发布取代的结果。
重载失败时，新观察者仍可先读取旧的已发布组合，后续轮询会报告加载错误。
`material_residency::value` 按参数 GUID 返回覆盖或默认值，`textures` 按同一 GUID 取得选中的纹理快照，
像素通过该快照按 mip 读取，加载材质时不创建设备对象。

### 场景对象的运行时材质覆盖

在 Game 域没有组件借用或系统执行时，用场景组件地址取得 Renderer 的当前版本。
[mesh_renderer::apply](../../engine/include/gneiss/function/scene/mesh_renderer.h) 按从零开始的槽序和参数 GUID 修改运行时值。
以下代码假定 `instance` 是已提交的场景实例，`address` 是网格组件地址，`assets` 属于当前 World 的项目。

```cpp
auto version = instance.find(entities, address);
if (!version)
  return;
const gneiss::mesh_renderer::change tint[]{{color_id, caors::vec4{1, 0, 0, 1}}};
auto edited = gneiss::mesh_renderer::apply(entities, assets, *version, 0, tint);
if (!edited)
  return;
const gneiss::mesh_renderer::change clear[]{{color_id, std::nullopt}};
auto restored = gneiss::mesh_renderer::apply(entities, assets, *edited, 0, clear);
```

修改和清除分别在下一次场景提取时可见。同一帧提取前连续执行时只看到最终值。
重复提交相同意图返回原版本。修改任一槽后须使用返回的新组件版本，旧版本写入或场景卸载后写入返回 `stale`。
组件持有稀疏覆盖，清除最后一项后释放，已提取的快照独立保活。保存场景或预制体只采集原始资产引用。
窗口客户端按资产 GUID 对同一配置的共享材质建立一次驻留需求，启动时等到首个绑定就绪。
项目资产管理器发布新版本后，客户端逐帧推进读取和设备准备，检查所有引用槽及其驻留网格级别的顶点布局。
即使某槽暂时有局部覆盖，也要保证清除后可使用新的共享绑定。布局不兼容时保留旧绑定。
客户端只在启动时从磁盘安装场景包。换版由资产管理器的发布驱动，不轮询磁盘，也不替换场景、网格或环境贴图。
旧场景的内嵌材质没有对应资产，不参与此流程。

有覆盖的槽独立观察同一材质。共享绑定与局部绑定可在不同帧就绪。
首次发布前沿用共享绑定，后续更新准备中或失败时沿用该槽上次成功的绑定。
新输入取代旧候选，清除覆盖后恢复共享绑定。已撤销的准备任务可以结束，但无法再发布到该槽。
资产移除会终止原句柄的观察，已提交的绑定仍可绘制。重新登记同一 GUID 需要重新取得句柄。

场景组件和内部 `material_watch::apply` 共用[参数校验与纹理驻留逻辑](../../engine/include/gneiss/resource/media/residency.h)。
当前唯一绘制项直接绑定的有限 float、vec4、纹理资产引用和采样器可在同一批次修改，不允许切换离线 Feature。
重复 GUID、类型不符、未声明的写入、非法采样器和无法取得句柄的纹理都会使整批失败。
显式写入继承值仍保留覆盖意图，清除最后一项也推进局部修订。
同一资产换版后按新定义重验，类型不兼容时交付失败，清除覆盖后可重新继承。修改不写回共享资产。
`poll` 以 `publication` 标识来源发布，以 `sequence` 向同一设备槽交付有序更新。
观察者借用同一项目的资产管理器，保留当前基材质版本的程序和纹理块引用。
局部纹理按材质的目标配置取得驻留句柄，同一观察者中多个参数引用同一纹理时共享读取。
`apply` 成功只表示逻辑修改已提交。`poll` 跟踪局部纹理的独立发布序号，复用相同快照的像素，
缺少时异步读取完整 mip 链。读取期间的修改合并到本次交付。任一资源未就绪时等待，读取失败时整组报错，
设备槽保留上一次成功绑定。数值和采样器变化不重读已就绪的程序和像素。
清除局部纹理恢复基材质固定的依赖，基材质换版后重新继承。已交付的输入独立保活。
保留期间纹理块仍占 CPU 预算，复制输入不复制底层像素。

内部 Renderer 按一次提取的组件版本和图元序号定位逻辑槽。异步准备前通过 `mesh_resources::slot`
取得目标，向 `apply_meshes` 提交变更实体的全部局部绑定。省略的槽恢复共享材质，未提交的实体保持原状。
客户端使用 `sync_meshes` 提交该 World 网格通道的完整集合，缺席的实体会被移除。
服务扫描世界矩阵、组件版本、网格安装与各级驻留状态、实际材质绑定，只将变化提交给 Granit。
同一实体重新安装渲染组件时，先移除旧代理，再创建新代理。无变化时保持同步点，提交失败保留上次成功状态。只提供部分实体时仍须使用 `apply_meshes`。

增量断序时可以补齐缺失批次。无法补齐时，用 `restore_meshes` 提交完整集合，空集合清空场景。
成功后进入新 epoch，序号归零，旧视图状态和槽目标失效。失败时仍使用原基线。
`sync_meshes` 在序号耗尽时自动走同一恢复路径。

仅在同一资源表内使用目标。场景代、实体、组件实例或修订、网格安装代、槽序或材质身份不匹配时整批拒绝。
重新安装网格后须重新取目标，不能凭相同下标迁移覆盖。

[渲染内部接口](../../engine/src/function/rendering/material_binding.h)的 `read_material` 按固定快照
读取目标程序和所选纹理的全部 mip，先读最粗级。任一级失败都不发布新绑定。设备线程用 `service::prepare_material` 提交准备，
由宿主推进设备并调用 `poll`。等待时返回空，失败不交付绑定，成功后由 Granit 材质快照保活布局和绑定组。
请求只能取回一次，设备需持续存活。

同一渲染服务内，材质请求按固定纹理快照和线性或 sRGB 采样格式复用完整 RGBA8 mip 链和默认视图，按完整的 `sampler_desc` 复用采样器。
准备中的请求可共享一次上传。失败后下一次申请重新创建失败的资源。缓存最多保留 64 个纹理条目，
按全部 mip 的像素总量限制为 64 MiB，优先淘汰最久未申请的条目。这个预算仅约束缓存持有的引用。
`clear_material_cache` 主动释放缓存引用，在途请求和已发布材质独立保活。不同渲染服务之间不共享设备对象。
CPU 侧按快照读取像素，Granit 的 `texture_upload_request` 借用完整 mip 链，按块行分批提交。
单级可跨越 16 MiB 的手动批次上限，上传完成后才创建视图。原生调用方可用
`sampler_desc::uniform(sampler_filter::linear)` 或逐项指定过滤与寻址。
构建还受单个产物 64 MiB 上限约束，4096×4096 的未压缩 RGBA8 加上 mip 和头部在打包时就会超限。
[用例](../../tests/integration/rendering/material.cpp)展示如何生成源文档。
`gneiss_assetc` 的物理材质入口保持独立。

### 标准贴图省略规则

客户端标准 Forward 按贴图 GUID 选择布局。模板和对应的独立 Shader 只需声明实际使用的标准贴图及配套采样器。
例如只声明基色和遮蔽时，网格需要 UV0，无需切线。渲染服务复用 Granit 的白色纹理和默认采样器，
补齐标准光照程序所需的金属粗糙度和自发光输入。未声明法线贴图时直接使用不需要法线贴图的布局。

中性资源随设备上的渲染服务按需创建，不生成资产 GUID，不写入分包。清空缓存不撤销已开始发布的绑定。
省略必须以整对为单位。采样器身份错配、已声明的纹理缺失、固定依赖校验失败仍会报错。
独立绘制程序继续要求完整绑定。

## 在场景包中加入物理材质

[物理材质](../../engine/include/gneiss/resource/physics/material_io.h) 是 CPU 数据值。以下命令复用上面的工作目录。
`--init-physics` 写入类型对应的身份键。后续构建通过身份文件选择类型，不根据扩展名猜测。

```powershell
$material = Join-Path $work.FullName "rubber.json"
[IO.File]::WriteAllText($material, '{"friction":0.8,"restitution":0.5,"density":1100.0}')
& $assetc --init-physics $material
& $assetc 7 2 msgpack (Join-Path $work.FullName "mixed") $scene $material
```

三个字段均须显式提供有限数值。摩擦系数非负，恢复系数在 0 到 1 之间，密度按 kg/m³ 计且必须大于零。
未知字段会使输入失败。安装后用 `assets.acquire(asset::ref<physics_material>{id}, 7)` 建立需求。
同包只表示共同交付，构建库可在 `source_input.dependencies` 单独声明依赖关系。
本路径不创建刚体或图形资源。

## 构建并按块读取网格和纹理

使用下列命令初始化两份已有源文件并生成一个新包。输入类型由身份文件中的活动键确定。

```powershell
& $assetc --init-mesh triangle.obj
& $assetc --init-texture color.ppm
& $assetc 7 1 msgpack media-1 triangle.obj color.ppm
```

[CPU 导入器](../../tools/asset/src/media_import.cpp)只接受以下子集，超出范围会拒绝输入。

- `--init-mesh` 和打包按内容识别 OBJ 与[二进制 glTF 2.0（GLB）](../../tools/asset/src/glb.cpp)。
  GLB 只导入一个静态网格的局部几何，使用一个内嵌 BIN，不解析外部文件。节点变换、材质和纹理由 Gneiss 场景另行指定。
  暂不支持文本 `.gltf`、动画、蒙皮、变形目标、压缩几何、稀疏访问器以及除 `KHR_texture_transform` 外的必需扩展。
  - 支持 1 至 256 个三角形图元，可省略索引。所有图元须采用相同属性组合。按顺序支持位置、位置加 UV0、
    再加法线、再加四分量切线。有 UV0 的组合可在顶点末尾追加 UV1，上传到位置 4。属性均为 float32。UV0 直接使用，切线的第四分量须为 +1 或 −1。
    上传时保留作者切线方向并按法线正交化。未提供切线时，按与 OBJ 相同的规则从法线和 UV0 尝试生成。
  - 一个图元对应一个槽，按文件顺序绑定，源材质编号不作为资产 GUID。多槽网格仅支持单级。
    块 1 带作者切线时使用 `positions_uv0_normal_tangent`，依次存 XYZ、UV、法线 XYZ 和切线 XYZW。
    多槽块 2 使用 `section_indices`，在 `indices` 个小端 uint32 全局索引后追加每段的排他结束位置，
    以索引个数计。结束位置严格递增，均为 3 的倍数，最后一个等于 `indices`。
- OBJ 可含空行和 `#` 注释。每个 `v` 后有三个有限坐标，每个 `f` 有三个角，整个文件统一使用正整数位置索引、`位置/纹理坐标` 或 `位置/纹理坐标/法线` 索引，均从 1 开始。
  贴图网格用 `vt u v` 提供两个有限坐标，面只能引用已声明的位置和 UV。导入时保存 `(u, 1-v)`，位置、UV 和法线的不同索引组合在接缝处拆成独立顶点。
  法线用 `vn x y z` 在面之前声明，必须有限且非零，导入时归一化。
  单级文件直接写面。多级文件从第一组面前的 `g lod0` 开始，依次写 `g lod1` 等，最多 15 级。
  各级共享顶点，每级至少一个三角形，三角形数不得递增。精度顺序由作者指定，工具不自动简化网格。
  块 1 按语义存小端 float32 XYZ（`positions`）、XYZUV（`positions_uv0`）或 XYZUV 后接三个法线分量（`positions_uv0_normal`）。块 i+2 是第 i 级从 0 开始的小端 uint32 三角形索引。
  旧读取器无法加载新语义。未提供法线时按绕序生成面法线。提供法线时，上传按三角形从翻转后的 UV 求切线，按角正交化并保留镜像方向。
  若 UV0 退化或无法生成有效切线基，该图元保留作者法线和纹理坐标，不提供切线属性。
  纯色和无需切线的贴图材质仍可使用该图元。切线空间法线贴图要求图元所有顶点都有有效切线，
  缺失时拒绝绑定。同一网格的其他图元独立判断。零面积三角形、越界索引和非有限属性仍会被拒绝。
  当前不跨面平滑切线，也不导入 OBJ 材质组。
- `--init-texture` 和打包按内容识别 PNG 或 PPM，宽高各为 1 至 4096，单源大小限制仍适用。
  PNG 支持每通道 8 位静态图，验证块边界和 CRC，保留直通 alpha，不应用颜色配置文件。拒绝 APNG。
  PPM 使用 P6、无注释、最大值 255，像素紧接头部的分隔符，透明度固定为 255。
  两者统一生成顶行在前的连续 RGBA8。每次宽高减半向下取整，最小为 1，直到 1×1。
  奇数尺寸按整数区间分配全部样本，按通道对字节求平均并四舍五入，未做色彩空间转换。

从 GNIX 或 GNPK 安装后，用 `assets.acquire(asset::ref<texture>{id}, 7)` 建立需求。
取得 `handle.try_snapshot()` 后，在项目控制域用 `world.spawn(assets.read_chunk_async(*snapshot, mip + 1))`
请求单级数据。网格使用 `asset::ref<mesh>` 和上述块号。加载描述时仅读取文件头和前缀，
版本固定文件句柄和块表，不占用块缓存额度。内存挂载的句柄仍会保活底层文件。
应以新文件替换旧文件，避免原地改写。换包后原项目仍能读取旧快照。跨项目返回 `invalid`，
编号越界返回 `bounds`，管理器关闭后拒绝新请求，已取得的块可独立保留。
块读取失败不会撤销描述快照，调用者应检查每次读取结果。此路径只交付 CPU 字节。

[CPU 驻留](../../engine/include/gneiss/resource/media/residency.h)支持在项目控制域用 World 提交一次性请求。项目应保留至任务排空。
`world.spawn(asset::load_mips(assets, snapshot, first))` 从最小图开始逐级读取，返回的 `first` 是实际可用范围起点。
`world.spawn(asset::load_lods(assets, snapshot, mask))` 先读共享位置和最粗级，再读位集合指定的其他级。
例如掩码 1 请求第 0 级，`select(i)` 优先选第 i 级，缺失时寻找最近的更粗级。
基础数据失败、关闭或取消会使请求失败。部分成功时检查 `failure` 或 `failures`。
结果持有块，释放后缓存可驱逐。此流程尚未聚合逐帧需求。

### 从一份 GLB 构建多个资产

把[示例文件](../../tests/tools/asset/collection.glb)复制到工作目录，在该目录执行以下命令。

```powershell
& $assetc --init-glb collection.glb
& $assetc 7 1 msgpack collection-1 collection.glb
```

- 这条路径提取所有静态网格和内嵌 PNG。示例生成两个网格和一张纹理。节点层级、变换和图元的材质分配仍需另行指定。
  需要生成材质实例时，导入前指定[项目 PBR 模板](glb-reimport.md#导入标准-pbr-材质)。
  单网格入口 `--init-mesh` 继续只取几何，两种身份文件不能互换。
- 普通 GLB 无需修改源文件。首次导入为缺少持久标识的对象分配局部键和独立的资产 GUID。
  `.meta` 中的 `S` 行记录已确认的源文件摘要，`L` 行记录该版本的定位符、局部键和数据块短摘要。
  场景与材质引用 `+` 行末的资产 GUID。请将 `.meta` 与源文件一起提交，旧工具无法读取新增的定位记录。
- 导出方可在 mesh 或 image 的 `extras` 顶层提供持久标识，例如 `{"gneiss_id":"11111111-1111-4111-8111-111111111111"}`。
  非零 GUID 须在同类对象中唯一且跨导出稳定。带标识的对象按类型和标识自动匹配，声明无效时拒绝导入。
  若所有对象都有持久标识，重排或修改内容后直接构建即可。只新增带标识的对象时执行 `& $assetc --sync-glb collection.glb`。
- 同一源文件只列一次。上限为 4096 个对象，128 MiB 输入预算同时计入 GLB 原始字节与提取后的数据块。
  整组复用同一次解析，任一输出无效都不能发布。修改 GLB 或身份映射会使整组构建指纹失效。
  `--split` 按输出条数计数。

缺少持久标识的对象在文件变化后需要[显式确认重导入](glb-reimport.md)。已发布的包可以继续使用。

## WAV 导入和按帧读取

原生资产工具需要初始化 [miniaudio 子模块](../../3rd/README.md)，关闭资产工具、离线混音和设备输出的播放器无需此依赖。
首次运行 `& $assetc --init-audio music.wav`，随后用 `& $assetc 7 1 msgpack audio-1 music.wav` 构建。
[导入器](../../tools/asset/src/audio_import.cpp)接受 RIFF/WAVE 整数 PCM（格式码 1），单声道或双声道、
16 或 24 位、8000 至 192000 Hz。保持采样率与声道顺序，24 位量化到 16 位会损失精度。
产物为小端交错有符号 PCM16。每块最多容纳 `max(16384, ceil(总帧数 / 16))` 帧，末块按实际长度写入。

安装索引后用 `assets.acquire(asset::ref<audio_clip>{id}, 7)` 建立需求。取得快照后，在项目控制域提交
`world.spawn(asset::read_pcm(assets, snapshot, first, limit))`。帧号从零开始，零长度或起点越界返回 `bounds`。
读取在当前块末尾或音频末尾停止。每个调用方按 `chunk.view().size() / (2 * snapshot->channels)` 推进各自的帧号。
到达 `snapshot->frames` 时停止。切片固定对应块，处理完及时释放。管理器关闭后拒绝新读取。
该路径用于 CPU 数据准备，未接入音频设备、混音回调或 Opus。

## 离线播放与混音

配置时加 `-DGNEISS_OFFLINE_AUDIO=ON` 并初始化 miniaudio。选项默认关闭。开启后也不打开设备。
[音频上下文](../../engine/include/gneiss/function/audio/audio_context.h)由 Application 在启动成功后按需创建。
控制操作和手动混音在宿主线程串行执行，不从设备回调调用。以下用例中的 `clip` 是当前项目的音频快照。

```cpp
auto* audio = app.audio(clip->rate);
if (!audio)
  return false;
auto id = audio->play(clip, &world);
if (!id)
  return false;
std::array<float, 1024> stereo{};
// 在独立的离线宿主中限次推进，等待第一段数据。
bool mixed = false;
for (unsigned round = 0; round < 100; ++round) {
  app.poll();
  auto state = audio->status(id);
  if (!state || state->failure)
    break;
  if (state->buffered >= 512 || state->buffered == clip->frames) {
    mixed = audio->mix(stereo);
    break;
  }
}
audio->stop(id);
return mixed;
```

示例只输出第一段，轮询次数为示例上限。连续播放时由宿主循环调用 `app.poll()` 推进所有 Voice 的预填，按需调用
`mix` 生成交错浮点立体声，单声道复制到左右两路。首次创建固定输出采样率，输入可使用不同采样率。
最多 16 路，每路预留 1024 帧立体声，PCM 环总计 128 KiB。音量范围 0 到 1，合成后限幅。
容量满时拒绝新请求。非拥有句柄销毁不停止播放，结束或失败的状态可查到显式停止或槽位复用为止。

`pause`、`volume`、`seek` 和 `stop` 针对单次播放。跳转撤销旧读取并清空该路缓存。
欠载补静音并累计 `missing`，媒体游标只推进已消费帧。自然结束后的静音不计入欠载。
不传 World 的播放属于全局。停止 World 后，混音跳过相关播放，宿主下一轮轮询回收对应槽位。
宿主停止时先关闭音频再排空项目任务，无需再次混音。

## 路由、渐变和空间音频

所有播放默认送入 `audio_bus::sfx`，内建 `music`、`sfx`、`voice`、`ui` 初始均接入 `master`。
`route(id, bus)` 改变单次播放的去向。`connect(child, parent)` 调整父总线，拒绝环路和修改主总线的父级。
枚举仅用于运行时，不要将它序列化为持久身份。以下操作使用同一个已启动的音频上下文。

```cpp
auto id = audio->play(clip, &world);
if (!id)
  return false;
emitter_pose source;
source.transform.position = {2, 0, -3};
if (!audio->route(id, audio_bus::sfx) || !audio->listener(world, {}) ||
    !audio->emitter(id, source) || !audio->bus_volume(audio_bus::sfx, 0.5f, 2400)) {
  audio->stop(id);
  return false;
}
```

- `bus_volume` 从当前增益线性变化至目标，单位为输出帧。48 kHz 时 2400 帧为 50 ms。
  省略帧数则立即切换。`mute(bus, true)` 使整个子树静音，播放和渐变继续推进。
  总线控制队列容量为 32，满时返回 false，未接纳的修改不会改变路由或目标值。
- 每个 World 可设置一个监听位姿。使用世界坐标，右手系、+Y 向上、−Z 向前，位置为米，速度为米每秒。
  先调用 `listener`，再为该 World 的播放调用 `emitter`。外部变换改变时由控制端重新提交位姿。
  发声锥角使用弧度。空间声源先合为单声道，使用 miniaudio 计算距离衰减、方向增益和多普勒。
  传入 `std::nullopt` 恢复原声道。全局播放不绑定监听器。
- `pitch(id, factor)` 接受 0.25 至 4 倍，音高和播放速度同步变化。多普勒系数限制为 0.5 至 2 倍。
  重采样使用整数相位和线性插值，未增加降采样抗混叠滤波。游标按消耗的源帧计，欠载按缺失的输出帧计。
  跳转会清空分数相位。高倍速时需更频繁地预填，1024 个源帧不保证覆盖一次大缓冲请求。

## 可选的原生音频设备

配置 `-DGNEISS_AUDIO_DEVICE=ON` 会启用同一个音频上下文和 miniaudio 设备支持，默认关闭。
在宿主线程调用 `audio->start_device()` 启动系统默认播放设备，失败时返回 false，仍可离线混音。
设备运行时 `mix` 拒绝手动输出。用 `app.poll()` 持续推进预填和完成回收，未预填的帧按欠载处理。
`audio->stop_device()` 等待设备退出并恢复手动输出，保留仍有效的播放和游标。
整个宿主关闭会自动关闭设备。设备模式下应在 World 停止后继续轮询，直到该域的停止请求已处理。

- 每个 Voice 有一条 16 项的单生产者、单消费者命令队列。暂停和音量提交失败时保留原设置。
  状态中的暂停表示控制端已接受的设置，混音端在下一批输出时应用。
- 停止和跳转使用独立标记。控制端撤销旧读取，混音端释放该槽的访问权后才能再次写入新区间或复用槽位。
  停止后句柄立即失效，回调已经开始处理的一批样本可能继续输出。若设备挂起，可显式关闭设备完成交接。
- 混音端只访问预分配的命令、PCM 和计数器。结束事实留在每槽的原子标记中，控制端核对后释放快照。
  关闭设备时先等待 miniaudio 结束回调，再由宿主接管剩余标记，无需额外一次设备回调。
- 启用资产工具和设备的集成测试显式使用空设备运行独立回调线程。手动运行
  `gneiss_cook_test --probe-output` 可用静音探测默认播放设备的启动和关闭。该探测不验证扬声器音质。

## 可选的独立块压缩

默认输出原始块。要使用 Deflate，初始化 `3rd/miniz` 子模块，在工具与目标构建中都加上
`-DGNEISS_DEFLATE=ON`，并准备 C 编译器。构建命令可改为
`& $assetc --deflate 7 2 msgpack (Join-Path $work.FullName "build-2") $scene`。
GNLA 第 2、3 版的存储编码 1 表示 zlib 封装的独立 Deflate 块。未启用该能力的读取器返回 `unsupported`。

压缩策略改变构建键和物理摘要，逻辑摘要仍基于原始内容。解压前检查物理摘要、逻辑描述、输出长度和预算。
除整份输入预留外，块预算须同时容纳解码状态、临时输出与最终共享字节。解压后归还临时额度，缓存与切片共享最终额度。
默认预算可能先于 64 MiB 的单块格式上限耗尽。解码拒绝截断、尾随输入、长度不符与逻辑块摘要不符。
