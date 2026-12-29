<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 当前引擎分层

[无窗口宿主](../../runtime/app/headless/main.cpp)通过 Application 组合项目与 World。World 管理模拟时钟、实体和调度，场景实例负责把场景数据转成实体。资产加载与文件读取在基础层完成，领域代码负责把结果应用到仍然有效的对象。

运行时使用同一套 Caors 对象和类型身份。应用退出需等待在途工作排空，关闭路径可对照[宿主用例](../../tests/engine/headers/consumer.cpp)与[World 测试](../../tests/engine/scene/world_shutdown.cpp)。[渲染服务](../../engine/src/function/rendering/service.h)在设备线程为每个已绑定的 World 维护一份
Granit 场景。[应用层绑定表](../../engine/src/application/render_binding.h)检查项目归属并协调解绑。
服务按绑定标识查找场景，以停止令牌拒绝后续提交。标识不保活 World 或 GPU 资源。
网格读取、材质读取和准备任务经同步回调交回 World 接纳，服务只保存任务句柄。
宿主按基线和连续序号提交渲染对象变更，每个视图从当前快照准备标准 Forward 配方，
独立保存阴影缓存。同一应用进度的多个视图复用只读快照。快照槽满时只重试发布，保留已应用的变更。
拾取从对应视图取得相机、尺寸和快照，按发起时的对象表解析结果。视图释放或改变尺寸后，旧请求作废。
客户端在 Game 域复核实体代次和组件安装身份。宿主取得配方后追加输出并提交渲染图，解绑世界时撤销尚未取出的准备结果。
[应用层提取](../../engine/src/application/render_extract.h)在 Game 线程读取宿主指定的相机、方向光与网格实体。
它只在 ECS 结构边界复制已传播的世界矩阵和组件值。实体失效、同一网格实体重复出现或姿态尚未传播时整批失败。
相机和光源沿本地负 Z 轴朝前，相机上方为正 Y 轴。快照不借用组件，也不包含设备对象。
[离屏用例](../guides/building.md#宿主-shader-工具与跨后端绘制验证)仍由宿主选择实体、提供网格和材质并提交增删变更。
完整渲染与设备协作见[目标设计](../design/README.md)。

## 执行域

Game 由宿主线程推进。后台模式下，Application 为项目创建一个 Caors 线程池，所有新建 World
默认共享这组 ECS workers。调度器只将标记为 worker 的合适系统交给 Jobs。显式调用
`use_workers` 可覆盖单个 World 的选择。手动模式保留独立配置 ECS 的能力。

场景解析与资产解码共用一个 Data 队列，普通任务和续体分别按 `data_capacity` 限制。
通过 Caors executor lane 限制同时执行的解码任务为一个，避免长解码占满帧作业所需的线程。
该限制不保证固定线程身份或帧延迟。注册代只读共享，回调与 Game 仍可能并发，执行所需的临时状态应按调用隔离。
资产管理器在 Game 域检查和发布结果。后台任务不能阻塞等待 Game 或其他排在同一队列的任务。

停止时先关闭业务接纳并传播取消，宿主继续轮询。运行时排空后释放项目和 World，关闭 Data 和 Game，
待执行器停止后再释放共享 workers。已开始的 Jobs 要等实际退休再释放其输出。

## 源码归属

下表列出 [engine/src](../../engine/src/) 的实现和对应的原生接口领域。目标列使用构建时内部名称。

| 目录 | 现行职责 | 构建目标 |
| --- | --- | --- |
| `infrastructure/io`、`vfs`、`asset` | 读请求、挂载解析、产物与项目资产加载 | `gneiss_io`、`gneiss_vfs`、`gneiss_artifact`、`gneiss_assets` |
| `infrastructure/reflection`、`math` | 注册代、加载器和组件能力目录、姿态校验 | 原生头文件，按需编译 |
| `resource/scene`、`physics`、`media`、`audio` | 文档、解析器、描述记录与媒体块读取 | 数据及注册实现合编到 `gneiss_scene_data`，块读取调用方还需资产库 |
| `function/world`、`ecs`、`transform` | World 时钟与任务域、实体存储与调度、层级变换 | 合编到 `gneiss_world` |
| `function/scene`、`asset` | 场景实例化与领域准备、资产槽的 ECS 写回 | `gneiss_scene_runtime`，资产槽为头文件 |
| `function/audio` | PCM 播放、混音和可选设备 | 启用音频时构建 `gneiss_audio` |
| `application` | 组合注册、管理项目与 World、协调关闭 | `gneiss_application` |

[构建配置](../../cmake/testing/architecture.cmake)检查受管目标间的直接链接。
`ctest -R gneiss_isolation` 另查源码中的直接包含，包括同一构建目标内的领域边界。
这两项检查无法推断前置声明、模板实参或回调中的业务语义，评审时仍需核对所有权与实际调用。
[领域用例](../../tests/engine/)和[资产工具用例](../../tests/tools/asset/)由集成入口统一装配。
