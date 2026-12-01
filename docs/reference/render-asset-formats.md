<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Render 资产格式

Runtime Mesh 优先使用二进制；Mesh、Material 与 Texture 描述使用严格 UTF-8 JSON。所有格式仅由
内部 Loader 使用，资源 URI 规则见[资产 URI、目录挂载与缓存](assets.md)。

## 作者文件的持久身份

`gneiss_assetc register <源文件>` 为已有的 `.material.json`、`.png` 或 `.ktx2` 创建相邻的
`<源文件>.meta`，并输出新资产的 GUID。在源目录中保存和提交这两个文件，移动时一起移动。
重复登记会报告失败，原身份保留。当前发布 Sidecar 使用同卷硬链接，源目录必须支持创建硬链接。

`gneiss_assetc scan <源目录>` 按 GUID 顺序输出身份与相对路径。扫描只读，发现缺失的源文件、
缺失的 Sidecar、重复身份、未知 Sidecar 类型或不支持的版本时报告错误。首版材质和纹理的
`settings` 为空对象，`sub_assets` 为空数组。登记与扫描只处理身份，资源内容由对应的导入器验证。

## Loose 构建与按版本读取

运行 `gneiss_assetc build-loose <源目录> --output <构建目录>`。输出目录需支持同卷硬链接。
每个非空源文件以原编码保存为一个完整载荷，材质 JSON、PNG、KTX2 分别记录各自的编码。
Loose 材质 JSON 的根对象接受 `parameters` 和 `textures`。两者均可省略，分别采用默认材质参数与空槽位。
构建和运行时使用同一份 Meta Schema，未知字段、重复字段和越界参数会导致解码失败。提供 `textures`
时需写满五个槽位，沿用材质纹理槽的既有顺序。例如
`"textures":["d37553e3-45c8-4a29-ae26-ada3069d81ec",null,null,null,null]`。
每个非空引用必须指向同一构建中登记的纹理。旧材质的 `texture_uris` 需要先替换为对应 GUID。
构建端只从有类型的纹理引用收集必需依赖，多槽共用同一纹理时索引只记录一次，载荷仍保留原槽位。

编辑器在保存成功后使用同一个发布器，把工程资产根目录中已登记的输入构建到 `asset://.gneiss-loose/`。
该生成目录可从版本管理中排除。[材质编辑指南](../guides/material-editor.md)说明如何编辑、保存和观察回执。

工具按资产 GUID 排序生成二进制索引。索引和载荷都位于 `objects/<小写 SHA-256>`。
已有同名对象先验证长度和摘要。最后一次同卷重命名替换 `manifest.json`；此前失败时仍可打开上一次构建。
并行发布的可见版本由最后一次成功替换决定。历史对象留在磁盘，失败构建也可能留下无索引引用的对象。

磁盘索引以四字节 `GNLR`、32 位版本 2 和 32 位记录数开头。每条记录依次写入资产 GUID、稳定类型 GUID、
32 位 Schema、32 位编码、64 位载荷字节数、32 字节 SHA-256、32 位必需依赖数及对应的升序 GUID。
整数按小端编码，GUID 按标准字节顺序保存。版本 1 的构建目录需重新运行 `build-loose`。
当前 Schema 为 1，编码 1、2、3 依次对应材质 JSON、PNG、KTX2。重复或无序的身份、未知类型或 Schema、
错误长度、缺失的依赖和错误的依赖类型均会使打开索引失败。材质 Reader 的 `descriptor().required`
可在读取载荷前取得。通过同一份 `loose_storage` 打开其中的 GUID 即可固定到该构建的纹理版本。

将构建目录挂载到文件服务后，`co_await asset::loose_storage::open_async(files, "res://")`
读取 Manifest 并校验索引。`storage.open(id)` 按 GUID 取得 Reader，`co_await reader.read_async()`
返回通过长度和摘要校验的原始字节。Reader 可以在索引释放后使用，已经取得的惰性任务也可以在 Reader
释放后启动。再次发布后，旧 Reader 继续定位原版本。对象被删除时返回 `not_found`，返回字节的大小
或摘要不符时返回 `io`。完整读取受文件服务的单文件和缓冲预算约束。

### 加载材质与切换构建

`asset::manager` 使用已经打开的 `loose_storage` 和 Meta 注册表。宿主为 CPU 类型登记与构建索引一致的
类型 GUID，并用 `.metadata(asset::loader_ops{load_function})` 提供加载函数，随后冻结注册表。
`load_function` 接收拥有 Reader 和依赖版本的 `asset::load_context`，返回
`async::task<result<meta::any>>`。成功值必须拥有该注册表中对应类型的原生对象。

对于内置材质、PNG 和 KTX2，`asset::create_builtin_loader_registry()` 返回已冻结的注册表。
宿主需要添加其他类型时，可在单独的可写表中先登记 Serialization 基础类型，再调用
`asset::register_builtin_loaders(registry)`，完成其余登记后冻结。

材质结果的原生类型为 `asset::material`，包含 PBR 参数和五个已固定的纹理版本。多个槽位引用
同一纹理时共享同一个版本，空槽位保存空快照。纹理结果为 `asset::texture`。PNG 解码为单级 RGBA8，
存在显式 sRGB 块时记录 sRGB，其余 PNG 的传递函数留空。二维 RGBA8 KTX2 保留所有受支持的 Mip
及容器声明的传递函数。解码失败的必需纹理会阻止材质发布。

```cpp
asset::manager assets{std::move(storage), registry};
auto material = co_await assets.load_async<asset::material>(material_id, stop_token);
if (material) {
  auto frame = material->acquire();
  consume(frame->parameters, frame->textures);
} else {
  report(material.error());
}
co_await assets.shutdown_async();
```

同一构建内，同一 GUID 的并发请求共用一次加载和解码。缓存保留该次尝试的成功值或错误。
类型化加载返回可复制的 `asset::handle<T>`。任一副本存活时，资产保持驻留。
`handle.acquire()` 取得当前成功版本的 `asset::snapshot<T>`，可跨线程只读使用。
`collect_garbage()` 回收已结束且无驻留的缓存，先前取得的快照可继续读取。
材质 Loader 从 `context.required` 取得同一构建中的依赖，材质的五个槽位各保存一个固定的纹理快照。

在文件服务所属线程打开新索引并调用 `assets.apply_build(std::move(storage))`。
不同索引会刷新仍驻留或仍在加载且存在于新索引的资产，其他资产在下一次请求时加载。
相同索引摘要可重复提交。已缓存 GUID 改变类型时，整个切换返回 `invalid_argument`。
切换成功表示 Manager 已接收该索引。各资产独立发布，已有 Handle 在新版解码成功后读到新版；
解码失败时仍可取得上次成功版本。新请求及 `load_status(id)` 返回本次错误，删除的资产返回
`not_found`。旧构建的在途请求返回 `cancelled`，关闭会等待这些 Loader 收尾。

请求、请求取消及等待者析构均在文件服务所属线程执行。向单个等待者的 stop token 请求取消后，
该等待以 `cancelled` 结束，其余等待者继续。关闭后拒绝新请求；宿主继续分发文件完成通知，直到
`shutdown_async()` 返回，再关闭文件服务。已交付的版本可以独立存活。

## Mesh Binary v3

建议扩展名为 `.gneiss-mesh`。只读写 v3；v1、v2 和未知版本返回 `unsupported_version`，
旧二进制资产必须重新导入。多字节整数与 IEEE 754 Float32 固定为小端序，所有 Offset 相对文件起点。

| Offset | 大小 | 字段 | 值或含义 |
| ---: | ---: | --- | --- |
| 0 | 4 | magic | ASCII `GNMS` |
| 4 | 2 | version | `3` |
| 6 | 2 | header_size | `80` |
| 8 | 4 | flags | 0..3；位 0 表示 UV1，位 1 表示颜色 |
| 12 | 4 | vertex_count | 唯一顶点数 |
| 16 | 4 | index_count | UInt32 索引数，必须是 3 的倍数 |
| 20 | 2 | vertex_stride | `72` |
| 22 | 2 | index_size | `4` |
| 24 | 8 | vertex_offset | `80` |
| 32 | 8 | index_offset | 16 字节对齐 |
| 40 | 8 | file_size | 必须等于实际文件大小 |
| 48 | 24 | bounds | 局部 AABB min Float3、max Float3 |
| 72 | 8 | reserved | `0` |

顶点固定依次保存 Position Float3、UV Float2、Normal Float3、Tangent Float4、UV1 Float2、
线性 RGBA Color Float4，共 72 字节；随后填充到 16 字节边界，再保存 UInt32 索引。
UV1 缺失填零、颜色缺失填白，但对应 flags 为零，解码后仍返回空的可选属性数组。
切线必须逐顶点提供，XYZ 为与法线正交的单位向量（误差 `1e-4`），W 为 `+1` 或 `-1`。
编码器不生成切线；缺失或无效直接报错。glTF 导入器保留作者手性并正交化切线，
缺失或可修复的共线切线使用 MikkTSpace 生成；无法生成有效切线时导入失败。

Decoder 验证版本、数量乘法、步长、Offset、文件边界、AABB、索引范围和属性值。
边界必须与顶点计算结果一致；UV 有限，颜色分量位于 0..1。Runtime 向 Render Service 提交
唯一顶点与索引，由后端通过 Index Buffer 绘制。

Mesh 构建处理器版本已提升至 3，旧缓存键失效；应从作者源重新导入并 Cook。
这不改变下文 JSON Mesh 的独立版本规则。

`gneiss_assetc inspect` 输出摘要，`validate` 只校验，`dump <file> --format json` 按需生成完整 Debug
JSON。Debug JSON 的格式标识为 `gneiss.mesh.debug`，不是 Runtime 输入。

## Mesh JSON v3

建议扩展名为 `.mesh.json`。仅接受 `gneiss.mesh` v3；v1、v2 和未知正整数版本返回
`unsupported`，诊断路径为 `/version`。旧资产需重新导入或显式补齐 UV 与单位法线。

`topology` 只支持 `triangle_list`。顶点数量至少为 3 且是 3 的倍数；
`vertices`、`uvs`、`normals` 数量必须一致，分别包含 3、2、3 个有限 float 分量。
UV 允许负数和大于 1 的平铺坐标，不截断或取模；采样寻址由材质决定。
法线使用右手坐标系，长度允许 `1e-4` 误差。不再隐式填充 UV 或进入旧版无光照兼容路径。

```json
{
  "format": "gneiss.mesh",
  "version": 3,
  "topology": "triangle_list",
  "vertices": [[-0.5, -0.5, 0], [0.5, -0.5, 0], [0, 0.5, 0]],
  "uvs": [[0, 0], [1, 0], [0.5, 1]],
  "normals": [[0, 0, 1], [0, 0, 1], [0, 0, 1]]
}
```

## Material

仅读写 `gneiss.material` v6，建议扩展名为 `.material.json`。v1–v5 和未知版本拒绝加载。
格式头独立保留，其余字段直接对应 `material_description` 的持久化成员：

```json
{
  "format": "gneiss.material",
  "version": 6,
  "parameters": {
    "color": [1.0, 1.0, 1.0, 1.0],
    "metallic": 0.0,
    "roughness": 1.0,
    "alpha_mode": 0
  },
  "texture_uris": ["", "", "", "", ""]
}
```

`parameters` 与 `texture_uris` 必需，未知字段和重复字段拒绝。parameters 的成员可省略，
保留 C++ 默认值。`color` 默认白色，为线性 RGBA，各分量位于 0..1；metallic 默认 0，
roughness 默认 1，均位于 0..1。texture_uris 必须是五项字符串数组，顺序为
base color、MR、normal、AO、emissive；空字符串表示没有纹理，不能使用 null。
参数还包括 `normal_scale`（默认 1，有限值）、`occlusion_strength`（默认 1，0..1）、
`emissive`（默认 `[0,0,0]`，线性 RGB 各分量 0..1）、`alpha_mode`（整数 0 opaque、1 mask、2 blend，默认 0）、
`double_sided`（默认 false）、`alpha_cutoff`（默认 0.5，有限非负）。
所有枚举保存为整数，超过底层整数范围或未定义的枚举值均拒绝。
MR 的 G/B 通道分别保存粗糙度/金属度，AO 使用 R；基础颜色和自发光纹理使用 sRGB，其余使用 linear。
作者材质只保存参数和 URI，不保存 RID 或后端对象。运行期材质及帧快照保留纹理依赖。

`parameters.sampling` 省略时五槽均使用 UV0、linear、trilinear、repeat；提供时必须为五项数组，顺序为
base color、MR、normal、AO、emissive，每项提供以下六个整数；缺失成员保留对应默认值：

| 字段 | 值 |
| --- | --- |
| `uv_set` | 0 或 1；引用 UV1 时网格必须提供 UV1 |
| `mag_filter` / `min_filter` | 0 nearest、1 linear |
| `mip_filter` | 0 禁用 Mip、1 nearest、2 linear |
| `address_u` / `address_v` | 0 repeat、1 clamp、2 mirror |

glTF 导入输出 v6，保留五类纹理、逐槽 UV/采样、Alpha 模式、双面及 COLOR_0。
UV2 及以上显式拒绝；法线缺切线时按其所用 UV 集生成。透明由 Granit 在每 View 的不透明阶段后
进行对象级排序；不保证相交三角形的精确透明顺序，不包含折射/OIT。
GPU 使用统一包含 UV1/Color 的布局与对应标准变体；缺失顶点色补白色，基础颜色与 Alpha 各乘一次。
负缩放的绕序与切线空间修正由 Granit 公共管线处理。

## Texture

建议扩展名为 `.texture.json`：

```json
{
  "format": "gneiss.texture",
  "version": 2,
  "source": "asset://textures/white.png",
  "color_space": "srgb",
  "usage": "default"
}
```

作者资产中的 `source` 可以指向 PNG；`color_space` 必须为 `srgb` 或 `linear`，由描述文件明确指定，
不从 PNG 元数据推断。资产构建会生成直到 1×1 的完整 Mip 链，再确定性转换为同名
`.gneiss-texture` 并重写运行资产中的 URI。相同图像不能由多个 Texture 描述同时声明为不同颜色空间。

纹理描述仅接受 v2；旧版本返回 `unsupported`。`usage` 必填：普通纹理使用 `default`，
法线纹理使用 `normal` 且要求 `color_space: "linear"`，用于生成法线 Mip。
旧 v1 描述应迁到 v2 并补齐 `usage: "default"`。导入器版本提升至 4，纹理处理器版本提升至 6，
已有导入结果需重新导入并重新 Cook，避免复用旧描述和构建缓存。
Cook 对 sRGB 颜色先解码至线性光域再过滤；线性数据直接过滤；法线按向量过滤并归一化，
相消时回退为 +Z。Alpha 始终线性过滤，奇数尺寸使用面积权重覆盖边缘像素。
glTF 同图跨颜色/数据/法线用途时生成独立派生路径，MR 与 AO 共用 linear 变体，
base color 与 emissive 共用 sRGB 变体。纹理处理器版本与用途均进入缓存身份。
材质按逐槽 Mip 过滤设置访问 Mip 链；尚未 Cook 的 PNG 兼容路径仍只有基础级。

0.34.0 的运行容器只接受二维、单层、单面、无超级压缩的 `R8G8B8A8_UNORM` 或
`R8G8B8A8_SRGB` KTX2。Runtime 校验标识、DFD 传递函数、完整 Mip 数量、Level Index 范围和每级
字节数，再将全部 Mip 交给 Granit。图片宽高上限为 16384，解码后资源数据上限为 256 MiB。

`.gneiss-texture` 包含 Gneiss 外层 Header、Granit Texture Asset Manifest、BC7 优选负载和 RGBA8
回退负载。两种变体使用相同完整 Mip 链；颜色空间决定对应的 UNORM 或 SRGB GPU 格式。编辑器直接
运行尚未 Cook 的作者工程时保留 PNG 兼容路径。PNG 兼容加载包含 CPU 解码；Mip 生成和 BC7 编码只存在于工具路径。

运行纹理封装的 CPU 解码使用固定依赖 Granit 的 Manifest 接口，不要求创建窗口或初始化 GPU。
PNG 与 KTX2 的 CPU 加载同样不依赖窗口。

`gneiss_assetc inspect <file.gneiss-texture>` 校验外层封装、Manifest、二维完整 Mip 链、颜色空间、
RGBA8 回退与所有变体的负载 SHA-256，输出尺寸、变体格式和各 Mip 的字节范围、行跨度。
`validate <file.gneiss-texture>` 执行相同校验，仅输出通过提示。失败时向标准错误输出诊断并返回 1；
离线检查不判断当前 GPU 是否支持某种格式。

启用 Application 日志回调时，运行纹理首次建立 GPU 镜像会产生 `render.texture` 分类日志，来源为
`granit.render.texture`。消息包含 RID、阶段、变体下标、格式、Mip 数与所选负载字节数；缓存命中不
重复记录。`stage=ready` 表示批次提交和 Texture View 创建成功，不表示 GPU 已完成执行或最终画面
已验收。失败阶段为 `inspect`、`select`、`create`、`batch`、`write`、`submit` 或 `view`，结果码随日志
返回。日志经既有有界队列异步投递，极端拥塞时遵循日志队列的丢弃策略。

## 加载与生命周期

Loader 依次执行 VFS 读取、严格 JSON 校验、创建 Render RID 和缓存租约。相同 URI 与类型复用 RID；
相同 URI 不能解释为另一种资源类型。格式失败不永久缓存，修复内容后可重试。租约只借出 RID，不转移
销毁权；最后一个租约释放并清理缓存后，Loader 自动销毁 RID。
