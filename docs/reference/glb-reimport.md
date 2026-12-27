<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# GLB 材质与重导入

## 确认普通 GLB 的重导入

使用 [多资产导入](cooking.md#从一份-glb-构建多个资产) 的 `--init-glb` 创建身份文件后，随源文件保管 `.meta`。
以下示例使用 PowerShell 7，`$assetc` 指向 [gneiss_assetc](../../tools/assetc/command.cpp) 可执行文件。

源文件字节未变时可重复构建。重新导出后，若仍有缺少持久标识的对象，或有旧对象消失，先生成确认清单。
请为清单选用新的文件名。

```powershell
& $assetc --inspect-glb car.glb | Set-Content -Encoding utf8 car.map
```

保留完整的 `GNMAP1` 首行，包括两个摘要及可选的模板 GUID。对照 `# old` 的原定位符、短摘要及资产 GUID 和 `# current` 的当前定位符、摘要或持久键与名称。
位置、名称和短摘要仅供辅助核对。若两个网格交换了顺序，把 `mesh.0 ?` 中的问号替换为旧 `mesh.1` 的资产 GUID，
把 `mesh.1 ?` 中的问号替换为旧 `mesh.0` 的资产 GUID。每个问号都需要处理，包括未改动的图片。

- 确认新增时填 `new`。确认删除时另起一行写 `remove 旧资产GUID`，旧键及 GUID 作为墓碑保留。
- 只能在同类无标识对象之间一对一继承。当前不支持在持久标识与无标识之间迁移身份，也不自动改写外部引用。
- 无法确认时保留旧映射和已发布的包。缺项、重复指派、跨类型匹配、源文件或身份文件已变化都会使确认失败。

确认后执行以下命令，普通打包仍然只读身份文件。

```powershell
& $assetc --sync-glb car.glb car.map
if ($LASTEXITCODE -eq 0) { & $assetc 7 2 msgpack car-2 car.glb }
```

## 导入标准 PBR 材质

首次导入时使用 `--pbr 模板资产GUID` 为同一 GLB 的所有显式材质选择一个项目模板。
以下示例使用[测试模型](../../tests/tools/asset/collection.glb)和客户端的[基础色贴图模板](../../runtime/client/sample/textured.json)。
将模型复制到可写目录，使用尚未初始化的副本。

```powershell
$template = "4f2524f4-e7fa-4d0a-aa6d-8bbacd5803e9"
& $assetc --pbr $template --init-glb collection.glb
```

- 不加该选项时只导入网格和图片。已有多资产 GLB 可用 `--pbr $template --sync-glb collection.glb` 启用材质。
  无持久标识的新增材质需要在 `--inspect-glb` 和 `--sync-glb` 前都加同一组 `--pbr $template`，在确认清单中填写 `new`。
- 身份文件的 `T` 行保存模板 GUID，`glb.material.` 键对应独立实例。普通构建不再传模板参数。
  重导入不能直接替换模板，旧工具无法读取带有 `T` 行的文件。场景仍按图元顺序引用生成的材质 GUID。
- 构建时使用[带 Shader 支持的宿主](../../runtime/client/assetc.cpp)，同时提供 GLB、项目模板、Shader 和默认纹理。
  所有实例沿用普通材质的模板参数检查和依赖固定规则。示例见[构建测试](../../tests/integration/rendering/check_glb_material.cmake)。

### 转换范围

仅接收单面金属粗糙度材质。发光 RGB 与金属度共用一组参数，粗糙度、遮蔽强度和法线缩放写入表面参数。
标准 Forward 接管深度和混合，使用默认绘制状态的标准模板。双面及扩展材质会使这次导入失败。

- `OPAQUE` 忽略基础色透明度。
- `BLEND` 保留基础色透明度，带基础色贴图时乘以采样透明度。标准 Forward 按包中心深度从后向前排序，不保证相交表面的逐像素顺序。
- `MASK` 限无贴图的常量材质，模板也不能有默认贴图。基础色透明度低于 `alphaCutoff` 时剔除整个绘制，阈值支持 0 到 1，默认 0.5。贴图遮罩仍会拒绝导入。

基础色、金属粗糙度、法线、遮蔽和发光贴图引用同一 GLB 中的 PNG 资产，使用标准表面参数 GUID。
源材质未提供的贴图继承模板默认值。模板与 Shader 可[成对省略标准贴图](cooking.md#标准贴图省略规则)，由 Forward 在设备上补齐所需资源。源材质显式引用的贴图仍须有匹配参数。

贴图仅支持无变换的 UV0。两个方向可分别选择边缘钳制、重复、镜像重复。省略采样器或寻址参数时默认重复。
放大、缩小和 Mip 过滤独立设置，省略时选择线性。支持四种带 Mip 的缩小过滤组合（9984 至 9987）。
缩小过滤 9728 和 9729 仅采样基础级，分别使用最近邻和线性过滤。渲染端选用最近级并将最大 LOD 限为 0.25，
以保留缩小过滤和放大过滤之间的差别。
持久化规则见[材质联合校验](cooking.md#材质联合校验)。

## 从静态 GLB 生成 Prefab

使用上面的 PBR 导入命令，在唯一场景的 `extras` 中写入 `gneiss_prefab_id`。
首次导入使用 `--init-glb`，已有映射使用 `--sync-glb`。未启用 PBR 或未声明该字段时仍只生成原有子资产。
启用后，`.meta` 的 `glb.prefab.<场景标识>` 行末尾是实际 Prefab 资产 GUID。运行时按该 GUID 加载。

| 源对象 | extras 字段 | 重新导入约定 |
| --- | --- | --- |
| 场景 | `gneiss_prefab_id` | 保持不变以复用已有 Prefab 资产 |
| 每个节点 | `gneiss_id` | 在该 Prefab 内唯一，改名、重排或换父节点时保留。新对象分配新值 |
| 带网格的节点 | `gneiss_renderer_id` | 在该 Prefab 内唯一，修改绑定时保留，删除并新建组件时分配新值 |

以上字段均为非零 GUID 字符串。对象 GUID 由 Prefab 资产 GUID 和节点标识派生。
变换随对象保留，网格组件实例 GUID 另含渲染组件标识。导出端须保证标识不被回收复用。
缺少必要标识或标识重复时导入失败，名称和数组下标不参与身份匹配。

只接收单根树，所有节点都须可达。保留父子关系、兄弟顺序和局部平移、旋转、缩放。
每个图元须指定材质，按源顺序写入首槽和后续槽。矩阵变换、相机、灯光、GPU 实例扩展、
蒙皮、形变和动画不在支持范围内。最多 4096 个节点、128 层父子关系和 65536 个材质槽，
生成的 Prefab JSON 最大 16 MiB，计入整组输入预算。

在场景实例中覆盖材质时，`/surface` 替换首槽材质引用，`/additional_surfaces` 整体替换
后续槽列表。覆盖仅作用于目标实例。节点改名或重排可凭上述标识保留覆盖，但图元没有独立的
持久标识。若图元数量相同而顺序改变，[打包时的槽数检查](cooking.md) 无法识别错位，
须按新图元顺序复核材质。

启用 PBR 后，可在重新导出前后分别保存 `--inspect-glb` 报告，对照其中的 `# slots` 行。
每行依次列出网格、首槽材质和所有后续槽材质，重复材质按原样保留，`-` 表示没有显式材质。
带持久标识的对象显示源键，可在 `# old` 中查找对应的资产 GUID。缺少标识时仅显示本次
导出的定位符（例如 `mesh.0`、`material.1`），不能跨文件按编号匹配。

这些行属于注释，不参与 `--sync-glb` 身份确认。加入槽位后报告超过 512 KiB 时，
工具用 `# slots omitted: report too large` 代替全部槽位行，给确认文件预留空间。
若两个图元共用材质，交换它们可能得到相同的报告。此时仍需对照源模型检查实例覆盖。
