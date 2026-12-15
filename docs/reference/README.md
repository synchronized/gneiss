<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 模块与政策参考

> 隔离前的引擎、工具和接口说明对应 [legacy](../../legacy/README.md)。当前构建见[基础工程](../guides/building.md)。

[文档中心](../README.md) · [目标设计](../design/README.md)

## 接口与基础类型

- [API 稳定级别与兼容策略](compatibility.md)
- [C++ 调用边界与共享值类型](cpp-sdk.md)
- [Core 版本与结果接口](core.md)
- [引擎通用值](value.md)
- [内部数学类型与边界转换](math.md)
- [RID 有效性与 Service 生命周期](rid.md)
- [Type Registry 与反射元数据](reflection.md)
- [反射容器视图](reflection-containers.md)
- [序列化接口与格式后端](serialization.md)

## 宿主与平台

- [Application 生命周期、时间与主循环](application.md)
- [异步文件服务](file-service.md)
- [平台 IPC](platform-ipc.md)
- [游戏逻辑接入状态](game-module.md)
- [输入事件与状态快照](input.md)
- [输入动作映射格式 v1](input-map-format.md)
- [诊断回调](diagnostics.md)
- [日志消息契约](logging.md)
- [同步对象通知](events.md)

## 世界与绘制

- [World、Entity 与内部 ECS 边界](world.md)
- [Scene Tree、Entity 映射与 Transform](scene-tree.md)
- [场景加载、实例与卸载](scene-instance.md)
- [Render 资源、ECS 组件与帧提取](render.md)

## 工程与资产格式

- [工程文件格式](project-format.md)
- [资产 URI、目录挂载与缓存](assets.md)
- [场景文件格式 v4](scene-format.md)
- [Editor 资产索引格式 v1](asset-index-format.md)
- [Mesh Binary、JSON Mesh 与 Material 资产格式](render-asset-formats.md)
- [发布包清单格式 v1](package-format.md)
