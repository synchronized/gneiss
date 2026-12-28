<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 领域命名与身份

[目标设计](README.md) · [目录、分层与目标依赖](repository-layout.md) · [注册代与领域反射](reflection.md)

下表区分目标名称和候选名称。重命名不能改变已保存的身份、字段含义或磁盘布局。实际可调用的符号应查对应版本的头文件。

| 符号 | 归属 | 命名状态 | 契约来源 |
|---|---|---|---|
| gneiss::scene::object_record | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::object_graph | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::component_record | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::prefab_instance_record | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::hierarchy_attachment | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::object_address | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::component_address | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::property_address | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::object_reference | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::scene::component_schema_entry | Gneiss Scene | accepted | B01-D01 / [World](world.md) |
| gneiss::asset::ref | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::handle | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::snapshot | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::manager | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::registry | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::catalog | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::loader | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::entry | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::version | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::tools::importer | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::asset::tools::cooker | Gneiss Asset | accepted | B01-D02 / [Asset](asset-manager.md) |
| gneiss::physics::world | Gneiss Physics | accepted | B01-D03 / [Physics](physics.md) |
| gneiss::physics::context | Gneiss Physics | accepted | B01-D03 / [Physics](physics.md) |
| gneiss::physics::rigid_body | Gneiss Physics | accepted | B01-D03 / [Physics](physics.md) |
| gneiss::physics::collider | Gneiss Physics | accepted | B01-D03 / [Physics](physics.md) |
| gneiss::physics::body_handle | Gneiss Physics | accepted | B01-D03 / [Physics](physics.md) |
| gneiss::world | Gneiss | accepted | GC-A01/04 / [Layout](repository-layout.md) |
| gneiss::scene::scene_asset | Gneiss | accepted | GC-A01/04 / [Layout](repository-layout.md) |
| gneiss::scene::prefab_asset | Gneiss | accepted | GC-A01/04 / [Layout](repository-layout.md) |
| gneiss::rendering::service | Gneiss | accepted | GC-A01/04 / [Layout](repository-layout.md) |
| gneiss::vfs::provider | Gneiss | accepted | GC-A01/04 / [Layout](repository-layout.md) |

## 公共命名契约 GC-A04

1. Namespace 表达领域，不表达物理层级。
2. 类型名不机械重复领域名称。
3. 保留区分职责、身份及生命周期的必要限定词。
4. 跨领域组合代码优先保留 namespace 限定。
5. Rendering 主 Service 为 `gneiss::rendering::service`。
6. VFS 基础 Provider 为 `gneiss::vfs::provider`，修订 VFC23。
7. Asset Tools 公共 namespace 为 `gneiss::asset::tools`；不冻结物理 include/Target 拼写。
8. 后缀职责：manager 管理状态及生命周期；service 长期领域能力；registry 注册事实；catalog 可查询定义；context 操作依赖与权限；provider 提供能力；loader 加载构建；resolver 解析；builder 构建；executor 执行；scheduler 编排；ref 非拥有或逻辑引用；handle 受管理对象句柄；id 身份；record 数据记录；description 描述数据；instance 实例；state 可变状态；snapshot 时点状态；view 表达观察或访问方式，不统一所有权。具体所有权与有效期由领域契约决定。
9. 建立 Canonical Symbol Inventory，不机械全局重命名。

### 领域命名补充

| 状态 | 公共名称 |
|---|---|
| Accepted GC-A04 | `gneiss::rendering::service`, `gneiss::vfs::provider`, `gneiss::asset::tools` |
| Accepted GC-A01/02/03 | `gneiss::scene::scene_asset`, `gneiss::scene::prefab_asset`, `caors::meta::stable_type_id`（Planned）, `world` |
| Accepted B01-D02 | `asset::manager`, `asset::loader`, `asset::tools::importer`, `asset::tools::cooker`（仅命名，不冻结 API） |
| Candidate，待领域核验 | `physics::service`, `audio::service` |

其他已有领域契约不因本清单而自动改名。实施前核对声明、引用、反射注册及测试。
