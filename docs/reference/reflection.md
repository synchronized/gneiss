<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 项目注册与反射

通过 `application::start(extend)` 在启动时登记项目类型。回调接收临时的 Caors
`registry_builder&`，不得保存该引用或访问尚未就绪的项目服务。登记返回失败、计划编译失败、
必要 Schema 导出失败或目录校验失败时，启动返回 `registration_failed`，不发布项目。
启用异常的构建中，回调抛出的异常经宿主清理后继续传播。

## 登记资产类型

1. 为原生类型指定稳定类型 ID，登记序列化字段或编解码能力。
2. 为同一类型显式声明 [asset::loader](../../engine/include/gneiss/infrastructure/reflection/asset_loaders.h)。
   `reflected<T, Decode>` 和 `streamed<T, Decode, Layout>` 请求采集与原位恢复计划，
   `document<T, Decode>` 请求构造计划。普通可序列化类型不会自动加入资产目录。
3. 解码时从传入的注册代取得 `plan<T>()`，读取器和临时对象按调用创建。后台模式下，解码与
   Game 可能并发，回调不能依赖宿主线程或保留输入字节的借用。
4. 启动成功后用项目自己的注册代查类型，再按[资产读取流程](assets.md)设置来源并请求加载。
   流式类型需要分块来源。完整的注册、解码、更新和错误示例见[资产测试](../../tests/engine/asset/assets.cpp)中的
   `project_loader`。

## 组件描述和 Schema

[组件目录](../../engine/include/gneiss/infrastructure/reflection/components.h)从冻结后的注册表派生。
只有声明持久化的组件才请求描述类型的采集和恢复计划。同一描述的操作要求由 Caors 合并。
注册代的 `description_schemas` 按描述类型的稳定 ID 索引不可变快照。多个组件可以共用一份描述。
离线工具也保留变换描述，便于处理没有运行时 ECS 的项目。

保存或迁移时通过组件描述查找当前 Schema，写入文档时仍以组件类型 ID 为键。
历史文档使用自身携带的快照，详见[作者文档与迁移](scene.md#作者文档与-schema-迁移)。

## 生命周期

项目持有完整的[注册代](../../engine/include/gneiss/infrastructure/reflection/generation.h)。跨异步边界保留
`generation_ptr`，在同代内借用类型、目录条目和计划。稳定 ID 相同也不能跨代混用原生类型和计划。
独立持有的 Caors 数据 Schema 可以在注册代释放后继续使用。当前项目运行期间固定一代，未提供动态换代或插件热卸载。
