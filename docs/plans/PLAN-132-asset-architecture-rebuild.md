<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# PLAN-132 新资产系统重建与旧链路退出

状态为实施中。原始需求见[设计草案](../design/asset-architecture-v0.5.md)，
所有权与兼容决策见 [ADR-133](../decisions/ADR-133-asset-system-replacement.md)，首版范围见 [VER-054](VER-054-0.54.0-asset-foundation.md)。

## 实施基线

| 当前入口 | 迁移起点 |
| --- | --- |
| [旧资产基类](../../engine/include/gneiss/engine/resource/asset_object.hpp)、[asset_ref](../../engine/include/gneiss/engine/resource/asset_ref.hpp) | 旧基类已改名为 `gneiss::asset_object`，`asset_ref<T>` 复制后共享对象所有权。后续分别迁移持久引用与运行时持有者。 |
| [资产管理器](../../engine/include/gneiss/engine/function/asset/asset_manager.hpp)、[Loader](../../engine/include/gneiss/engine/function/asset/asset_loader.hpp) | 已有请求复用、依赖与停止路径。把消费者可观察的保证移植到新入口，切换时移除该链路的旧发布路径。 |
| [IO 执行器](../../engine/src/platform/io/executor.cpp)、[Native 读取](../../engine/src/function/files/backends/native.cpp) | 复用实际运行的 libuv loop。对新 reader 验证范围、取消、回调排空和文件寿命，再决定底层搬迁范围。 |
| [Meta 快照适配](../../engine/include/gneiss/engine/resource/asset_serialization.hpp) | 旧适配从实际资源对象提取 URI。新资产引用能力绑定保存 GUID 的字段值，遵循 Meta Contract、access_mode 与 setter 写回规则。 |

## 材质链路的现有入口与退出条件

| 当前消费者 | 切换后可以移除的职责 |
| --- | --- |
| [作者材质描述](../../engine/include/gneiss/engine/resource/material/material_description.hpp)、[材质编辑模型](../../editor/ui/panels/material_editor_model.cpp) | 读写端全部改用有类型的 GUID 字段后，移除材质贴图的 URI 数组及其校验，保留领域参数校验。 |
| [IPC 资产消息](../../protocol/src/ipc_asset_protocol.cpp) | 材质重载的两端同时按 GUID 收发，在其余消息种类迁移前仍保留它们的旧定位逻辑。 |
| [运行时资产管理器](../../engine/src/function/asset/asset_manager.cpp)、[材质装配](../../engine/src/function/asset/loaders/material_loader.cpp) | 新 Manager 接管材质发布，Render 消费固定 CPU 版本后，删除旧材质加载分支与按 URI 比较依赖的代码。 |
| [材质编辑测试](../../tests/editor/material_editor_test.cpp)、[材质集成测试](../../tests/integration/assets/material_description_test.cpp) | 保留保存、重开与加载的断言，切换输入夹具；删除只检验旧格式的断言。 |

## 首版实施顺序

步骤 1 已完成。步骤 2 已有类型化持久引用 `asset::ref<T>`，其引用能力在字段所属注册表中
解析目标类型，JSON 以 GUID 或 null 往返。材质编辑器已在步骤 4 切换到同一作者 Schema。
材质、PNG 与 KTX2 的作者身份已接入 [assetc 登记与扫描](../reference/render-asset-formats.md#作者文件的持久身份)。
步骤 2 的[单块 loose 构建与发布](../reference/render-asset-formats.md#loose-构建与按版本读取)已接入 assetc。
索引使用 Meta 登记的材质与纹理类型 GUID。Native 集成测试验证移动源文件、跨发布旧 Reader、构建失败、
错误 Schema 以及对象损坏和缺失。步骤 3 已将材质的必需纹理 GUID 写入索引，并验证重建后分别从新旧索引
读取同一纹理的对应版本。[Manager](../../engine/include/gneiss/engine/asset/manager.hpp) 已支持单个不可变构建内的
共享加载、等待者独立取消、解码前交付固定依赖版本及关闭排空。Native 集成测试用登记在独立 Meta 表中的
测试 Loader 验证读取次数与版本身份；另通过[内置 Loader](../../engine/include/gneiss/engine/asset/builtin_loaders.hpp)
验证材质参数、实际 PNG 像素、KTX2 Mip、槽位复用及坏纹理的错误传播。
步骤 3 的 loose CPU 发布已覆盖类型化驻留、固定快照、显式驱逐和跨构建重载。Native 集成测试
覆盖同一 Handle 读到新像素、旧材质固定旧纹理、失败保留当前版本，以及旧请求迟到和关闭排空。
使用方式见[加载材质与切换构建](../reference/render-asset-formats.md#加载材质与切换构建)。
步骤 4 的注册材质已接通[编辑、保存与构建](../guides/material-editor.md)，Asset v6 通过 GUID 通知 Runtime，并回报 CPU 发布结果。
工程开发构建按 Sidecar 选择输入。CLI 的全目录构建仍校验每个支持的源文件均已登记。
步骤 5 接入场景与 Render 的新材质消费者。旧场景、派生材质和既有示例的渲染输入仍走 URI，待实际绘制切换后与旧 IPC 类型 `render_material` 一起移除。

| 顺序 | 改动与消费者 | 退出条件 |
| --- | --- | --- |
| 1. 释放名称、盘点旧入口 | 改名旧基类并更新派生类、类型约束和构建目标。列出材质从作者文件、Editor、协议到 Runtime、Render 的实际读写与发布入口。 | 现有调用通过构建，`namespace gneiss::asset` 可用；每个待删除入口能对应一个消费者或取消的需求。 |
| 2. 身份与 loose 产物 | 建立材质和纹理 Sidecar，分配资产 GUID。构建端输出可定位的不可变索引；持久类型用稳定 Type GUID。 | 移动源文件并保留 Sidecar 后仍能定位；重复 GUID、未知类型和错误 Schema 给出明确诊断。临时输出失败时旧构建仍可读取。 |
| 2a. C++20 协程 Async 模块 | 与步骤 2 并行，在 `gneiss/engine/async/` 定义通用协程协议。首个消费者是 loose reader 的范围读取；步骤 3 的 Manager 在此基础上共享加载，步骤 5 的 Client 负责跨执行器调用。 | 真实 IO 完成后在发起等待的执行器恢复。取消、完成与关闭相遇时，每个已接受的等待者只收到一次终态。 |
| 3. Manager 与版本发布 | 从已有 IO 建立 loose reader。引入 ref、handle、snapshot 和共享加载操作；Manager 持有操作，等待者可独立取消。由构建索引声明解码前必需依赖，Manager 验环并交付固定依赖快照。 | 两个等待者共享一次读取与解码；取消一个仍能完成另一个。迟到结果不能覆盖新版本。首次失败、重载失败、旧快照跨驱逐存活和服务关闭均可观察。 |
| 4. 编辑与持久化 | 新材质字段保存纹理 GUID。实现资产引用能力、字段遍历与依赖收集；将 Editor、仓内样例和涉及该字段的 IPC 读写端一起切换。 | 修改引用、保存、关闭、重开后 GUID 相同；getter 返回值经 setter 提交；写文件与收集依赖均触发零次资产加载。IPC 拒绝不支持的协议版本。 |
| 5. Runtime 与绘制 | Runtime 从空缓存加载同一份材质。Render 通过 Client 获取 CPU Snapshot，持有其 GPU 版本直至最后一次使用完成。 | 两个实体共用材质，删去一个仍能绘制；重载成功可见新纹理，重载失败保留旧图像。停止接收、取消、排空与退休均由各自所有者执行。 |
| 6. 删除与验收 | 切掉材质链路的旧加载/保存入口、双重状态、废弃消息、专用夹具和测试。其他仍有消费者的共享实现记入后续迁移表。 | 从仓内新项目数据跑通 Editor 保存到 Runtime 绘制。检查调用、CMake 目标、示例和文档入链；证据按实际平台写入 Record。 |

### C++20 Async 模块的首版交付

当前 [task](../../engine/include/gneiss/engine/async/task.hpp) 已能惰性启动、移动和单次等待，
首个 [范围读适配](../../engine/include/gneiss/engine/io/read_range.hpp) 在现有文件服务所属线程
启动和恢复。Native 测试覆盖成功、越界、文件不存在及等待者提前销毁后的关闭排空。
首个 [loose Reader](../../engine/include/gneiss/engine/asset/loose_storage.hpp) 绑定不可变内容摘要，
在文件服务所属线程恢复，按完整载荷校验版本。Manager 已使用同线程的 `shared_operation<T>`，
允许单个等待者取消或提前析构；跨执行器恢复和通用根任务管理按下述要求继续实施。

- `task<T>` 惰性启动、只移动、单消费者。`async_runtime` 持有已启动的根任务，负责取消和排空；
  异步读取在返回惰性任务前保活文件状态，调用方随即释放文件句柄也能安全完成。
- `completion_state<T>` 把后端完成事件转为一次结果。`executor` 负责投递恢复，
  `invoke_on` 支持 Client 在 Game 执行器上调用 Manager，成功或失败均恢复到调用方执行器。
  Native 优先适配[现有任务调度器](../../engine/include/gneiss/engine/core/tasks/scheduler.hpp)和
  [IO 执行器](../../engine/include/gneiss/engine/platform/io/executor.hpp)，通用协程层独立于 libuv。
- `shared_operation<T>` 为同一次操作提供多个独立等待者；Manager 决定同一资产的请求如何合并，
  取消单个等待者只结束其等待。关闭时先拒绝新任务，再保持执行器可调度直至已接受的完成通知排空。
- 在 `tests/engine/async/` 用可控执行器覆盖完成早于挂起、取消与完成竞态、队列满时的完成投递、
  成功及失败的恢复位置和带在途操作关闭；用真实 loose 读取验证 IO 回调与任务帧寿命。
  Web 以逻辑执行阶段验证恢复语义，浏览器主循环持续推进。

## 后续里程碑与依赖

1. 在稳定的 loose 链路上增加 Cooked/Pak、变体选择与 CAS。Reader 绑定不可变的构建索引和包表；
   Manifest 切换后，旧 Snapshot 请求旧 chunk 只可取得原版本数据或明确的版本不可用错误。比较 loose 与 packed 的逻辑结果。
2. 迁移 Mesh、Scene、Prefab 及其余现有资产消费者，覆盖场景实例化、覆盖路径、资源分享和程序化资源。
   每迁完一类，删除其旧入口。最后一个消费者退出后移除旧资产管理器、基类、注册路径和构建目标。
3. 在材质 Pull 路径上扩展 GPU 上传调度与设备重建，验证提交后取消、迟到回调和 GPU 最后使用条件。
   在可定位的 chunk 与 GPU 版本上增加 Mip/LOD、HTTP Range、背压与预算测试，实测后确定参数。

## 测试与需要拍板的时点

单元测试沿用 `tests/engine/asset/`、`tests/engine/render/`，新增异步或 IO 行为时在相应领域建立测试。
端到端验收使用 [材质编辑测试](../../tests/editor/material_editor_test.cpp) 与[材质资产集成测试](../../tests/integration/assets/material_description_test.cpp)
作为迁移起点。加入实际像素、持久文件或跨进程断言的位置按消费者确定。
行为继续有效就迁移断言，已有充分覆盖就合并，已取消的行为随旧实现删除。验证分层见[测试维护指南](../guides/testing.md)。

- **首次保存引用程序化纹理的材质前**：决定显式保存为资产、生成子资产或内嵌。普通有 GUID 的资产链路可先推进。
- **确定不可见对象的资源需求前**：决定重新可见时的可用性承诺，以及谁应持有显式驻留 Handle。共享资源和可见对象可先验证。
- 其他改变数据所有权或用户可见行为的选择，在对应步骤给出用例和推荐方案；常规目录、测试和内部接口调整由实施者处理。
