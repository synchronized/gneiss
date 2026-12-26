<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 确认普通 GLB 的重导入

使用 [多资产导入](cooking.md#从一份-glb-构建多个资产) 的 `--init-glb` 创建身份文件后，随源文件保管 `.meta`。
以下示例使用 PowerShell 7，`$assetc` 指向 [gneiss_assetc](../../tools/assetc/command.cpp) 可执行文件。

源文件字节未变时可重复构建。重新导出后，若仍有缺少持久标识的对象，或有旧对象消失，先生成确认清单。
请为清单选用新的文件名。

```powershell
& $assetc --inspect-glb car.glb | Set-Content -Encoding utf8 car.map
```

保留首行的 `GNMAP1` 和两个摘要。对照 `# old` 的原定位符、短摘要及资产 GUID 和 `# current` 的当前定位符、摘要或持久键与名称。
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
