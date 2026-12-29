<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 双区地牢

按[原生窗口指南](../../docs/guides/building.md#运行原生窗口客户端)配置构建目录后，在仓库根目录执行以下命令。

```powershell
cmake --build build/window --target gneiss_dungeon_run
```

窗口打开后，相机从蓝旗区向前穿过门洞，进入红旗区，再沿原路后退。路线走完自动退出。
按 Esc 可以提前关闭。客户端使用 `--route 分包目录 预制体GUID`，构建目标已传入这两个参数。
该模式适合以原点和负 Z 轴布置的预制体。

## 完整加载对照

两个区域随同一份预制体一起加载，往返期间 46 个模型实例都保持驻留。
没有角色移动、按区卸载或网格精度切换。测试按成功呈现次数推进，
相机高度为 1.85，步长为 0.1。第 0、120、240 步记录视图中的相机 Z 坐标 5.40、−6.60、5.40。
窗口最小化和交换链重建不推进路线。

- `elapsed_ms` 从创建 World 前开始，包含安装分包、加载、设备初始化和呈现。后两个值包含帧间等待。
- `peak_logical_bytes` 和 `peak_staging_backing` 分别是每次成功呈现后采到的设备资源逻辑字节和暂存分配容量的累计最大值。
  两者不能相加推算物理显存。帧间和首帧前已经释放的短时分配可能未被采到。
- 构建产物位于程序旁的 `dungeon` 目录。对比运行时应固定窗口大小、设备、构建配置和输入，记录缓存状态。

## 内容来源与布局

[Dungeon Remastered 1.0](https://github.com/KayKit-Game-Assets/KayKit-Dungeon-Remastered-1.0/tree/b0ca9bd96a8072ab36a3a5464f00ed1e06a16d07)
由 Kay Lousberg 制作，附[原始 CC0 说明](assets/LICENSE.txt)。仓库保存派生的
[GLB](assets/dungeon.glb) 和固定的资产身份文件，构建无需下载素材或重新初始化身份。

选取下表中的七个 `.gltf.glb` 文件，各复制一份网格和访问器，重排缓冲区偏移和索引，
保留作者法线与 UV，共用同一张内嵌图集和材质。将实例放到 `ZoneA` 和 `ZoneB` 下。
两区中心 Z 分别为 0 和 −12。下表的坐标相对各区中心，除火把外 Y 均为 0。

| 范围 | 网格 | 位置 |
| --- | --- | --- |
| 共用 | floor_tile_large | X、Z 各取 −4、0、4 |
| 共用 | wall | 侧墙 X 为 ±6，Z 取 −4、0、4，朝内。后墙 Z 为 −6，X 为 ±4，B 区另加中央一段 |
| 共用 | torch_lit | X 为 ±2.4，Y 为 2，Z 为 −5.2 |
| A | banner_blue、barrel_large | X 为 ±4，旗帜 Z 为 −6，木桶 Z 为 0 |
| B | banner_red、stairs | 红旗 X 为 ±4，楼梯 X 为 0，Z 均为 −6 |
