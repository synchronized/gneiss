<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 构建与测试 Gneiss

从仓库根目录运行。准备 CMake 3.23 以上、C 和 C++20 编译器。首次联网配置会引入
[CaorsBuild v0.1.0](../../cmake/dependencies/bootstrap.cmake) 和
[caors-core v0.16.0](../../cmake/dependencies/caors_pin.cmake)。两者独立版本化。
[构建入口](../../cmake/dependencies/caors.cmake)通过 CaorsBuild 探测目标系统和 C++ 编译器。
下例使用 PowerShell。Windows 安装 LLVM、Ninja、Visual Studio C++ 构建工具和 Windows SDK 后，
可用[根工程预设](../../CMakePresets.json)构建 Debug 版本。确保 `clang`、`clang++` 和 `ninja` 在 PATH 中。

```powershell
git submodule update --init 3rd/entt 3rd/miniaudio
cmake --preset windows-clang-debug
cmake --build --preset windows-clang-debug
ctest --preset windows-clang-debug
```

用 `cmake --list-presets=all` 查看当前系统可选项。配置、构建和测试使用同一个名称，
生成目录为 `build/<预设名>`。若目录仍有旧引擎缓存，先将其移走。

| 名称前缀 | 工具链 | 示例 |
| --- | --- | --- |
| `windows-clang` | LLVM 和 Ninja | `windows-clang-debug` |
| `windows-vs2022` | Visual Studio 2022 x64，构建和测试预设选择配置 | `windows-vs2022-static-release` |
| `linux-clang` | Clang 和 Ninja | `linux-clang-release` |
| `linux-gcc` | GCC 和 Ninja | `linux-gcc-static-debug` |

每个前缀均支持 `-debug`、`-release`、`-static-debug`、`-static-release`。
前两种使用动态 Caors，带 `-static-` 的使用静态 Caors。Gneiss 各领域库保持静态链接。
额外的 `windows-clang-profiling` 使用动态 Caors 和 `RelWithDebInfo`，可供外部采样分析，
当前未接入旧工程的 Tracy 插桩。

也可手动配置 Release 构建。

```powershell
git submodule update --init 3rd/entt 3rd/miniaudio
cmake -S . -B build/foundation -DCMAKE_BUILD_TYPE=Release -DGNEISS_BUILD_TESTS=ON
cmake --build build/foundation --config Release
ctest --test-dir build/foundation -C Release --output-on-failure --no-tests=error
```

首次验证请使用空构建目录。旧缓存可能引用已隔离的源码和 Granit。顶层默认启用测试，父工程嵌入时默认关闭。
[引擎目标](../../engine/CMakeLists.txt)可通过源码或安装包消费。当前无编辑器或图形示例。

## 依赖与运行库

- 源码构建默认使用仓库 `vendor/cache`，锁等待 300 秒。可指定绝对路径 `CAORS_BUILD_CACHE_DIR`、
  非负秒数 `CAORS_BUILD_LOCK_TIMEOUT` 和 `CAORS_BUILD_OFFLINE=ON`。
  联网配置一次后，将 `archives` 中以名称和 SHA-256 命名的 caors-build、caors、glm 归档
  复制到离线缓存的同名子目录。启用原生 IO 时还需 libuv。保留完整文件名。
  core 使用 [Release 附件](https://github.com/synchronized/caors-core/releases/tag/v0.16.0)，
  自动生成的源码归档不能通过该摘要。EnTT、miniaudio 和 miniz 仍按 Git 子模块固定，离线前按需初始化。
- 已有安装包可分别指定 `CaorsBuild_DIR` 和 `caors_DIR`，两者均指向相应 Config 文件的目录。
  也可用 `CAORS_TOOLS_ARCHIVE` 指定固定工具归档的绝对路径。切换源码和安装包时使用新构建目录。
- 父工程先加载兼容的 CaorsBuild 0.1.x，调用 `caors_configure_dependencies` 设置全局策略，
  再用 `caors_declare_dependency` 精确锁定 `caors` 和可选的 `libuv`。Gneiss 仅提供目录默认值，
  接受 0.16.x 的 core 和 1.52.1 至 2.0 之前的 libuv。相同版本须匹配摘要。
  多个子工程共享时建议由父工程先 `caors_add_dependency(caors ...)`，再 `add_subdirectory`。
  引入预装包时在共同父目录调用 `find_package(caors ...)`，确保所有子目录可见。
- `CAORS_LIBRARY_TYPE` 接受 `AUTO`、`STATIC` 或 `SHARED`。本地单体可用静态库，Web 使用静态库。
  跨模块共享 CAORS 对象时，父工程选择 `SHARED`，宿主与插件使用同一套目标和同一份运行库文件，
  工具链、配置及 CRT 必须匹配。Windows 下仓内可执行目标构建后会复制所选 DLL 到运行目录。
  升级到 0.16.x 时，Meta 成员句柄和操作表布局已变化，须一起重编译运行库、宿主和插件。
  安装包和宿主验证见[独立核验](../checklists/reconstruction.md#独立核验-caors)。

## 源码组织和默认装配

源码工程用 `add_subdirectory`，安装后用 `find_package(Gneiss CONFIG REQUIRED)`。
两种方式均可链接 `gneiss::engine` 使用原生 C++20 对象，公开入口位于
[engine/include/gneiss](../../engine/include/gneiss/)。旧的 `.hpp` 路径已移除。
例如把 `"application/application.hpp"` 改为 `<gneiss/application/application.h>`，
删除手工添加的 `engine/src` 和后端包含目录。

```cmake
find_package(Gneiss CONFIG REQUIRED)
add_executable(my_host main.cpp)
target_link_libraries(my_host PRIVATE gneiss::engine)
```

[消费者用例](../../tests/engine/headers/consumer.cpp)展示启动、创建 World、更新和停机。
只使用无依赖值类型时可链接 `gneiss::headers`。调用领域接口时选择对应的
`gneiss::io`、`gneiss::vfs`、`gneiss::assets`、`gneiss::world`、
`gneiss::scene_data`、`gneiss::scene_runtime` 或 `gneiss::application`。
`gneiss::audio` 仅在启用音频时提供。`<gneiss/config.h>` 的
`GNEISS_HAS_NATIVE_IO`、`GNEISS_HAS_OFFLINE_AUDIO` 和 `GNEISS_HAS_AUDIO_DEVICE`
控制可用接口。宿主与插件应使用同一配置头和匹配的工具链，不能自行修改宏。

[头文件验收](../../tests/engine/headers/tests.cmake)逐头独立编译。
公开头可以使用 Caors 类型。EnTT 由 ECS 模板的安装细节使用。
不要直接包含 `detail/`、引用 `engine/src` 或将私有原生句柄当作业务身份。
链接不会启动项目或自动注册业务类型。

### 安装与独立消费

顶层默认打开 `GNEISS_INSTALL`，作为子工程时默认关闭。以下命令在完成根工程 Release 构建后运行。
先选择尚不存在的安装目录，再移动整个前缀，以验证消费工程不依赖原位置。

```powershell
cmake --install build/foundation --config Release --prefix build/sdk-stage
Move-Item -LiteralPath build/sdk-stage -Destination build/sdk-relocated
cmake -S tests/engine/headers -B build/sdk-consumer "-DCMAKE_PREFIX_PATH=$PWD/build/sdk-relocated"
cmake --build build/sdk-consumer --config Release
ctest --test-dir build/sdk-consumer -C Release --output-on-failure --no-tests=error
```

Gneiss 领域库采用静态归档。安装包按构建时的版本和静态或共享链接方式核对 Caors。原生对象接口不承诺跨版本二进制兼容。
从源码引入的 Caors 随独立构建安装。使用外部 Caors 时需同时提供相同版本、相同链接配置的包前缀。
Windows 共享模式参见[消费工程](../../tests/engine/headers/CMakeLists.txt)中的 DLL 部署。
同进程的宿主和插件须复用同一个 Caors 共享库。

### 源码归属

下表列出 [engine/src](../../engine/src/) 的实现和对应的原生接口领域。目标列使用构建时内部名称。

| 目录 | 现行职责 | 构建目标 |
| --- | --- | --- |
| `infrastructure/io`、`vfs`、`asset` | 读请求、挂载解析、产物与项目资产加载 | `gneiss_io`、`gneiss_vfs`、`gneiss_artifact`、`gneiss_assets` |
| `infrastructure/reflection`、`math` | 注册代、加载器和组件能力目录、姿态校验 | 内部头文件，按需编译 |
| `resource/scene`、`physics`、`media`、`audio` | 文档、解析器、描述记录与媒体块读取 | 数据及注册实现合编到 `gneiss_scene_data`，块读取调用方还需资产库 |
| `function/world`、`ecs`、`transform` | World 时钟与任务域、实体存储与调度、层级变换 | 合编到 `gneiss_world` |
| `function/scene`、`asset` | 场景实例化与领域准备、资产槽的 ECS 写回 | `gneiss_scene_runtime`，资产槽为头文件 |
| `function/audio` | PCM 播放、混音和可选设备 | 启用音频时构建 `gneiss_audio` |
| `application` | 组合注册、管理项目与 World、协调关闭 | `gneiss_application` |

[构建配置](../../cmake/testing/architecture.cmake)检查受管目标间的直接链接。
`ctest -R gneiss_isolation` 另查源码中的直接包含，包括同一构建目标内的领域边界。
这两项检查无法推断前置声明、模板实参或回调中的业务语义，评审时仍需核对所有权与实际调用。
[领域用例](../../tests/engine/)和[资产工具用例](../../tests/tools/asset/)由原集成入口统一装配。

## World 与 ECS

[World](../../engine/include/gneiss/function/world/world_runtime.h) 使用固定的 EnTT 3.15.0 子模块。
包含 [scheduler.h](../../engine/include/gneiss/function/ecs/scheduler.h) 后，通过 `world.entities()` 在 Game 域配置。
[集成用例](../../tests/engine/scene/ecs.cpp) 可用以下命令单独复核。

```powershell
cmake --build build/foundation --config Release --target gneiss_ecs_test
ctest --test-dir build/foundation -C Release -R gneiss_ecs_test --output-on-failure --no-tests=error
```

1. 创建实体后用 `install` 安装值组件。保存身份用 `entity_id`，延迟替换还须保存 `version<T>` 返回的实例及修订。
   按值安装要求无异常移动构造和移动赋值。不可移动组件使用 `emplace<T>` 原位构造。借用只在当前同步回调有效，禁止保留裸引用。
2. 用 `provide<T>` 构造 World 资源，`attach` 借用活过 World 的服务，再用 `add<S>` 注册系统。
   `update` 参数通过 `query<T, const U>` 或显式 `system_context<T, const U>` 区分读写。
   未声明访问的系统独占执行。缺少绑定或依赖成环会在首轮执行前失败。
3. 默认顺序执行。原生宿主可通过 `use_workers` 共享 Caors 工作池，Worker 系统可指定分片大小。
   分片要求 const 更新函数、单个 Query、无服务或可写资源。系统自行保证捕获状态的并发安全。
   不支持线程的目标按相同逻辑分片顺序执行。
4. `application::tick` 执行各固定步及一次更新。每步和更新各有独立的结构窗口。
   `command_buffer&` 延迟修改结构，按系统拓扑序、分片和记录顺序执行。逐条检查 Ticket。
   `transaction` 支持批内新建、原位安装、批内父子连接和按版本替换或移除已有组件。
   同一个已有实例在一笔事务中只能修改一次。任一目标版本过期会撤销所有候选。
   事件在同类阶段的下一轮可见。
   `propagate` 成功后读取世界矩阵，脏节点及其后代在传播前读不到旧缓存。
5. 系统失败时检查 `world.faulted()` 和 `world.entities().last_failure()`。
   已执行的普通组件写入保留，未提交命令取消，故障 World 不自动重试。其他 World 继续运行。
   关闭时调度器按注册逆序调用系统的 `shutdown() noexcept`，随后释放组件和资源。

### 跨线程提交与资产写回

在 Game 域取得 `auto inbox = world.entities().requests()` 后，可以跨线程保存这个
[请求入口](../../engine/include/gneiss/function/ecs/endpoint.h)。它不保活 World，不能查询组件。
先向局部 `ecs::command_buffer` 记录操作并保存 Ticket，再调用 `inbox.submit(std::move(buffer))`。
返回 `accepted` 仅表示已经入队。返回 `full` 时缓冲仍归调用者，可以稍后重试。关闭后拒绝接纳，
未开始的请求取消。不要在当前 System 内等待自己的 Ticket。

结构队列最多容纳 256 批。每个结构窗口先取出外部批次，依次执行系统输出和已取出的请求；
播放期间新提交的请求进入下个窗口。独立的 `emit` 队列容纳 256 条事件，在 Update 结束时合并到系统事件之后。
延迟参数必须拥有引用的数据，负载析构函数应允许在取消线程执行。

通过 [组件能力](../../engine/include/gneiss/function/ecs/component.h) 为 Caors 类型登记
`component_adapter::describe<T>()`，在项目的 `reflection()->components` 中按稳定类型 ID 或本代原生类型 ID 查找。
持久化需显式开启，生成注册代时按描述类型编译计划。描述必须来自同一注册代。
`inspect` 读取运行组件，`capture` 读取作者描述。两种回调提供的 `const_any_ref` 都只在调用期间有效。

### 组件描述、激活与事务事件

默认描述与组件同型。需要分离作者字段和运行状态时，在首次使用组件前特化
`ecs::component_traits<T>`，并在 Caors 同一注册代登记组件和 `description` 指定的描述类型。
参考 [ECS 用例](../../tests/engine/scene/ecs.cpp)及[资产槽](../../engine/include/gneiss/function/asset/asset_binding.h)。

- 动态安装复制描述，播放时原位构造组件。`validate` 可拒绝无效输入，禁止发起 IO 或修改领域状态。
  `capture` 从当前组件生成描述。资产槽只采集逻辑引用。同一引用保留已有快照，变更引用时清空旧快照和错误，保留运行时变体。
- 自定义原子更新须明确声明 `atomic_update = true`。`prepare_update` 只读当前值，返回可为空的拥有型准备结果。
  `commit_update` 以无失败的 `noexcept` 操作接收准备值。准备失败时释放候选，已有组件保持原状。
- 需要激活的组件通过事务安装。只有能隔离副作用的实现才可声明 `isolated_activation = true`。
  所有更新准备好后依次调用 `activate`。对应的 `deactivate` 必须无失败，并能清理只完成部分激活的实例。
  失败或取消时按尝试顺序的逆序清理，正常移除、销毁及 World 关闭也会执行清理。
- `transaction::emit` 随事务记录事件。仅已提交事务的事件进入发布队列，顺序为系统普通事件、事务事件、
  外部事件。手动 `commit` 的事务在下一次 Update 结束时发布，再下一次 Update 才能读取。
  发布前 World 故障或关闭时，`unpublished_events()` 只保留丢弃的已提交事件总数，Ticket 维持成功。
  资源清理不能依赖事件消费者。

在所属项目的 Game 域安装 `asset_slot<T>` 后调用
[`load_slot(world, assets, id, source)`](../../engine/include/gneiss/function/asset/asset_binding.h)。
先检查 World 任务是否接纳，再从任务结果检查 `admitted`，最后核对 `completion.status()`。
每个成功启动的新选择都会清空旧快照并更换槽修订。提交时校验 World、实体、实例和修订。
已提交的加载失败会写入槽的 `failure`。邮箱拒绝时调用者可重新发起选择。

## Scene 与 Prefab 实例化

[对象图](../../engine/include/gneiss/resource/scene/graph.h)用 `scene_asset` 表达多根场景，用
`prefab_asset` 表达单根模板。原来的 `scene_record` 仍只为版本和网格引用提供读写，
原 `assetc --init` 的场景输入格式保持不变。新对象图使用独立的稳定类型 ID。

1. 每个对象以实例路径和对象 GUID 定位。组件记录包含对象内唯一的实例 GUID、组件类型和
   由描述计划采集的 `caors::value`。在同一对象上不能重复安装同类型组件。应用启动时由 Caors
   注册数学记录，宿主为 `caors::transform` 增加持久化组件能力。其他类型由项目注册。
2. 向[合成入口](../../engine/include/gneiss/resource/scene/resolver.h)提供同一快照下的 `prefab_library`。
   `resolve_scene(document, library)` 与 `resolve_prefab(ref, library)` 先展开 Base 和嵌套实例，
   再按顺序重放当前文档的覆盖。Variant 保留来源身份，实例增加外层路径。对象的 `links` 以
   槽 GUID 定位，目标组件 GUID 为空表示引用对象。内部地址随实例加前缀，外层绑定使用外层文档地址。
   展开环、缺失源、失效覆盖、悬空引用都会拒绝合成。普通引用允许互指。
   支持 Caors 属性值替换、重挂、绑定和删除当前子树。路径禁止位置下标。失败返回首个诊断，原文档保留。
   诊断时传入可选的第三参数 `&report`（`scene::replay_report`）。每次调用清空旧报告。
   `dependencies` 只能引用同一文档内在前的操作 ID。重复 ID 的操作全部拒绝。
   按模板来源、嵌套实例路径和操作 ID 定位 applied、already_satisfied、conflict 或 dependency_failed。
   同一文档内独立操作继续，存在冲突时整图拒绝交付。基础模板失败或预算耗尽时终止展开。
   对已展开的 Prefab 调用 `append_prefab`，提供独立实例 GUID、可选父地址及兄弟顺序。
   连接失败会保留原图。同一模板可重复使用，子对象的路径随实例加前缀。相同顺序的兄弟按记录顺序排列。
3. `scene::encode` 生成结构化值，使用 Caors 自描述 JSON 或 MessagePack 编码后可通过
   AssetManager 的 `set_source` 登记。文档加载在固定对象开销之外按解压后的输入大小预留驻留额度，
   这项计量不覆盖解码临时分配、所有容器开销或 World 内的组件内存。
4. 在所属项目 Game 域使用 [实例化入口](../../engine/include/gneiss/function/scene/scene_instance.h)。
   直接传入对象图时调用 `scene::prepared::prepare(project, world, graph)`。成功后用
   `view()` 取得查询入口，再选择同步 `commit(world.entities())` 或 `submit()` 入队。
   队列满时可重试。错误 World 不能消费准备结果。接纳后不可复用。
5. 已登记的资产可用 `scene::prepared::instantiate_async(project, world, ref, profile)` 加载，默认目标编号为零。
   领域组件可在 `component_traits<T>` 中定义 `prepare_async(description, asset::manager&, std::uint32_t profile)`，
   并在组件类型注册时追加 `.capability<scene::preparation>({scene::preparation::describe<T>()})`。
   该能力由 [Scene](../../engine/include/gneiss/function/scene/preparation.h) 查询，ECS 只接收安装操作。
   `prepare_async` 返回 `caors::task<std::optional<P>>`。候选 P 必须持有安装所需资源，T 可从 P 移入构造。
   组件适配器仅允许原注册代的同类型候选移交一次。移交后即使事务取消也不能复用。
   域准备按记录顺序执行，空结果使整批失败。同步准备和同步替换拒绝需要异步准备的组件。
   检查任务接纳和任务结果，再用 `instance::status()` 观察结构提交。单独轮询执行器不会提交结构。
   结合 `application::tick` 的返回值核对变换传播及帧发布。失败或取消的候选不提供实体 ID。
6. 提交后用 `find` 查询对象或组件，`resolve` 按声明对象所在路径或文档根解析地址。
   `bound(data, from, slot)` 查询自动绑定的目标实体和可选组件戳。绑定处于实例索引中，不写入业务组件字段。
   同型组件删除重装后旧组件地址失效。`authored_roots` 返回仍属于实例的原始根。
   Game 域任务在提交前调用 `instance::admit(data)`，失败时放弃任务。按值持有返回的
   `activity` 至访问结束，响应 `token()` 的停止请求。该机制只追踪显式接纳的任务。
   Scene 以实例 ID 作为 ECS 分组键，`data.group(entity)` 查询当前归属。只有 Scene 解释实例身份和任务接纳。
   在结构安全点调用 `try_unload(data)` 停止接纳，通知该实例的访问者退出。返回 `draining` 时
   驱动 World 任务，随后重试。返回 `released` 表示当前成员已移除，已迁出的对象保留。
   `invalid` 表示 World、成员或结构窗口不可用。`unload` 仅在本次释放成功时返回真。
   所有副本共享接纳状态，回放替换时旧实例仍有访问者或已开始卸载都会拒绝替换。

7. 用 `prepare_replacement(project, world, graph, old)` 准备整实例替换，提交方式与新增相同。
   回放时检查旧成员仍在，验证候选矩阵和激活结果后才移除旧成员。取消、失败或重复替换不会移除其他实例。
   已提交的实例身份保留在回执中，存活性通过对象查询判断。

首版运行入口只接纳非空展开图，最多 65,536 个对象、262,144 个组件和 64 层实例路径。
宿主为层级变换登记 Caors 的 `vec3`、`quat` 和 `transform`，项目扩展应避免重复登记。
组件描述需要能默认构造、由冻结计划恢复并移入候选。对象的名称与启用标记存入 `object_info`，
系统按需读取。外部模板和 Variant 在合成阶段处理，作者文档的迁移应在合成前显式完成。
[集成测试](../../tests/engine/scene/scene_instance.cpp)展示构造记录、两种编码和两条提交路径。

### 作者文档与 Schema 迁移

[作者文档接口](../../engine/include/gneiss/resource/scene/document.h)由编辑器或工具调用。作者格式 v1
使用独立的 Scene 和 Prefab 类型标识，保存本地对象、Base 引用、实例及其挂接、按顺序重放的覆盖。
文档版本独立于 Caors 自描述编码版本和每个记录的 Schema 版本。

1. 保存前调用 `capture_document(kind, contents, generation, base)`，仅 Prefab 可提供 Base。
   属性覆盖要填写目标组件的逻辑类型 `property_override::type`，以便在展开前迁移继承的属性。
   每种本地组件和属性覆盖涉及的类型对应一份完整描述 Schema，内含嵌套类型及其版本。
2. 用 `scene::encode(doc)` 生成结构化值，交给 Caors 自描述 JSON 或 MessagePack 编码器。
   读取时用对应解码器还原值，再调用 `read_document`。读取依靠随文档保存的历史 Schema，
   无需旧注册代。读取与保存仅检查本地记录，父边可以指向外部实例，完整层级在合成时验证。
3. 将场景交给 `migrate_document`，把相关 Prefab 的资产 GUID 与作者文档组成映射交给
   `migrate_library`。两者使用同一目标注册代。以逻辑组件类型为键提供 `migration_routes`，
   每条路线按顺序列出中间快照及相邻版本的 Caors 修订。单次升级只需一条修订。
   例如把版本 1 的 `old_amount` 改为版本 2 的 `amount` 时，修订使用描述记录的 GUID，
   同时迁移组件值、覆盖路径和替换值。代码回调与捕获资源由调用方保活至调用结束及路线销毁。
4. 成功后把场景的 `contents` 和模板库交给 `resolve_scene` 或构建库的 `scene_source`。
   单独模板可交给 `resolve_prefab` 或 `prefab_source`。失效路径、未知类型和缺失修订都会阻止升级，
   批量升级失败时不返回部分模板库。诊断中的 `source` 定位模板，`entry` 定位相关组件或覆盖。
   调用方应保留原始字节，尤其是格式版本未知或 Schema 无法解码时。迁移接口不执行磁盘写回。

原生工具可用[文档存储接口](../../tools/asset/src/document_store.h)保存单个 JSON 作者文件。
在单写者约束下调用 `stage_document(path, previous, doc)`，传入打开时的完整字节，新建时传空串。
每个版本上限 64 MiB。成功后调用 `recover_document(path)` 发布，进程中断后发现同名
`.pending` 时也调用该函数。恢复会验证 SHA-256、文档种类与结构，核对原文件后通过同目录
重命名替换。文件已经发布时仅清理日志。外部改写或日志损坏时保留现场，交给调用方处理。
调用方需处理文件系统异常。此流程依赖文件系统的原子替换语义，不保证断电持久性或多写者互斥。

## 离线构建资产

原生顶层构建默认包含 [资产构建库](../../tools/asset/src/cook.h) 和 [命令行工具](../../tools/assetc/main.cpp)。
用 `-DGNEISS_BUILD_ASSET_TOOLS=OFF` 排除两者。父工程嵌入时默认关闭，交叉编译不构建宿主工具。
[独立消费者](../../cmake/testing/fixtures/asset_tools_consumer/CMakeLists.txt) 演示通过仓内目标复用构建库。

构建库的 `scene_source` 和 `prefab_source` 将上述作者文档合成为独立构建输入。
缓存指纹包含展开后的内容，已展开模板无需作为运行时依赖随包发布。
命令行用 `--init-scene level.json` 和 `--init-prefab unit.json` 初始化已展开的自描述 JSON，
两者均由 `scene::encode` 和 Caors JSON 编码器生成。随后可混合输入普通打包命令。
独立工具识别内置 Transform，项目组件需使用带相应注册代的构建库。命令行不直接读取未展开的作者文档。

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
  每份输入只有一个活动键，支持 `scene`、`physics_material`、`mesh`、`texture` 和 `audio`。子资产映射在库中验证。
- 在本地单写者窗口初始化或更新身份。若中断留下 `.meta.pending`，使用 `& $assetc --recover $scene`。
  仅当旧内容匹配时继续替换，若新内容已就位则清理日志。遇到其他内容保留现场。仅覆盖进程中断，不保证断电持久性或跨进程互斥。
- 支持 `json` 和 `msgpack`，可以连续给出多个场景、物理材质、网格、纹理和音频路径。单源上限 16 MiB，输入合计 128 MiB，包上限 256 MiB。
  保存到新目录，输出每项 GNLA、`loose.gnix`、`packed.gnix`、`assets.gnpk` 与 `manifest.txt`。
  先写入同级临时目录并回读校验，复核输入和身份文件后再改名。已有输出目录不覆盖，失败可能留下 `.cook-*` 临时目录。
- 清单首行为 `GNBUILD1`，第二行为 Loose 索引摘要，第三行依次为包长度、前部索引长度、前部索引摘要和整包摘要。
  在可信渠道传递清单，按[开包流程](#打开和切换资产包)加载。打包索引由包头中的摘要校验。
- 复用同一个 Cooker 可命中内存缓存，键包含源内容与身份、目标、导入和编译设置、规范化依赖声明、工具实现与 Caors 固定提交。
  结果仍经运行时读取器校验。调用 `collect()` 回收无人引用的缓存项。当前无跨进程磁盘缓存、并行调度或 GPU 资源构建。
  构建按必需依赖的拓扑序推进。对于同时声明 `required` 和 `pinned` 的边，父项缓存键保守地包含子项的传递指纹。
  子项变化可能触发父项重建，即使父项输出的字节保持不变。实时绑定和身份引用不传播子项内容变化。
  普通网格引用只保留 GUID。库调用方可另外声明类型化依赖，必需依赖须在同次构建内构成无环闭包。

### 在场景包中加入物理材质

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

### 构建并按块读取网格和纹理

使用下列命令初始化两份已有源文件并生成一个新包。输入类型由身份文件中的活动键确定。

```powershell
& $assetc --init-mesh triangle.obj
& $assetc --init-texture color.ppm
& $assetc 7 1 msgpack media-1 triangle.obj color.ppm
```

[CPU 导入器](../../tools/asset/src/media_import.cpp)只接受以下子集，超出范围会拒绝输入。

- OBJ 可含空行和 `#` 注释。每个 `v` 后有三个有限坐标，每个 `f` 后有三个从 1 开始的正整数索引。
  单级文件直接写面。多级文件从第一组面前的 `g lod0` 开始，依次写 `g lod1` 等，最多 15 级。
  各级共享顶点，每级至少一个三角形，三角形数不得递增。精度顺序由作者指定，工具不自动简化网格。
  块 1 是小端 float32 XYZ，块 i+2 是第 i 级从 0 开始的小端 uint32 三角形索引。没有法线、UV 或材质组。
- PPM 使用 P6、无注释、最大值 255，宽高各为 1 至 4096，像素紧接头部的分隔符，单源大小限制仍适用。
  每级为连续 RGBA8，透明度固定为 255。每次宽高减半向下取整，最小为 1，直到 1×1。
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

### WAV 导入和按帧读取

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

### 离线播放与混音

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

### 路由、渐变和空间音频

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

### 可选的原生音频设备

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

### 可选的独立块压缩

默认输出原始块。要使用 Deflate，初始化 `3rd/miniz` 子模块，在工具与目标构建中都加上
`-DGNEISS_DEFLATE=ON`，并准备 C 编译器。构建命令可改为
`& $assetc --deflate 7 2 msgpack (Join-Path $work.FullName "build-2") $scene`。
GNLA 第 2、3 版的存储编码 1 表示 zlib 封装的独立 Deflate 块。未启用该能力的读取器返回 `unsupported`。

压缩策略改变构建键和物理摘要，逻辑摘要仍基于原始内容。解压前检查物理摘要、逻辑描述、输出长度和预算。
除整份输入预留外，块预算须同时容纳解码状态、临时输出与最终共享字节。解压后归还临时额度，缓存与切片共享最终额度。
默认预算可能先于 64 MiB 的单块格式上限耗尽。解码拒绝截断、尾随输入、长度不符与逻辑块摘要不符。

## 运行无窗口宿主

顶层构建生成 [gneiss_headless](../../runtime/headless.cpp)。下面以 Windows 多配置生成器为例。单配置生成器的程序位于构建目录下。

```powershell
$exe = "./build/foundation/Release/gneiss_headless.exe"
& $exe
Set-Content -LiteralPath build/foundation/scene.json -Encoding utf8 -Value '{"revision":29}'
& $exe build/foundation/scene.json
```

无参数时使用内置记录。指定文件时读取 UTF-8 JSON，成功打印 World B 接收的版本号并返回 0。
输入包含必填整数 `revision` 和可选网格引用 `geometry`，本轮运行时拒绝未知字段。
无效记录或任务失败返回 1，参数错误或文件不可读返回 2。此入口验证最小记录，未承诺完整场景格式或作者文档回写。

[Application](../../engine/include/gneiss/application/application.h) 启动后才提供项目借用。两个 World 共享同一次解码。
A 暂停并取消等待后，B 仍可读取结果。Game 和解码在同一宿主线程分轮执行。
只有 `tick` 推进帧，`poll` 只处理任务。停止后重复调用 `poll` 直到 `stopped`，再销毁宿主。
外部操作必须保活所属注册代。项目及 World 指针不可跨关闭完成点使用。
可向 `create_world(config)` 传入各自的固定步长、单帧裁剪和最大步数。非法配置或停止期间返回空指针。
注册回调返回失败时不发布项目。启用异常的宿主中，回调抛出异常时先启动清理再向调用者传播异常。

仓内调用 `project.load_scene_file(path, limit)` 默认按 JSON 解码。二进制记录显式传入第三个参数
`scene_format::messagepack`，不会按扩展名猜测。读取失败时检查 `scene_load::read_error` 获取 IO 错误。
场景中的 `geometry` 是 [`asset::ref<mesh>`](../../engine/include/gneiss/infrastructure/asset/ref.h)，只保存 GUID。
扫描会校验引用域和声明类型，不会触发加载。缺少字段、显式空 GUID 和未解析引用由 `decoded_scene::geometry` 区分。

## 项目资产与版本读取

[无窗口宿主](../../runtime/headless.cpp)将单份场景输入登记到项目的 [Asset Manager](../../engine/include/gneiss/infrastructure/asset/manager.h)。
示例 GUID 仅用于当前进程，文件内容不携带该 GUID。实际调用由上层提供稳定身份、不可变来源和单调递增的非零版本号。
登记前先挂载 VFS 来源。在控制域中使用下列顺序，`id` 是资产 GUID，`world` 是项目创建的 World。

```cpp
auto& assets = project.assets();
auto type = project.reflection()->registry.resolve<scene_record>().stable_id();
asset::ref<scene_record> scene{id};
auto registered = assets.set_source(id, {type, 1, "res://scene.json", 1u << 20});
if (!registered)
  return;
auto demand = assets.acquire(scene);
if (!demand)
  return;
auto waiting = world.spawn(assets.load_async(scene));
if (!waiting)
  return;
// 将 demand 和 waiting 交给对应的拥有者。宿主继续 poll，结果就绪后再读取。
```

- `set_source` 校验逻辑路径与同代 Loader，登记成功不保证文件存在。更换来源时提高版本号。资产版本号与场景内容的 `revision` 分别管理。
- `acquire` 建立驻留需求。复制 Handle 共享一份需求，独立获取分别计数。最后一个副本释放只撤销需求。无需求且没有当前加载任务时可用 `evict` 回收条目。
- `load_async` 在调用时确定版本并接纳生产者。多个等待者共享读取和解码。单个 World 取消不会撤销项目生产者。只需一次结果时可直接使用它。
- `try_snapshot` 和 `find_resident` 不发起读取。重新加载失败时，Handle 仍可取得上一次成功的版本，通过 `status().last_error` 查看失败原因。
- `remove` 使已有 Handle 停止提供快照。同一 GUID 重新登记时建立新条目。删除前接纳的固定版本等待者可以收到旧结果，旧结果不能再次发布。
- 应用停止后继续推进清理。存活的 Handle 无法再取得新快照。已经取得的 CPU Snapshot 独立保活数据、预算凭证和注册代。

当前登记场景记录与物理材质的 JSON 和 MessagePack 读取，按 GUID 和结果变体共享 CPU 版本。默认版本预算 64 MiB，按固定大小的原生数据计费，IO 缓冲另计。
控制域在发起读取前尝试预留固定大小的版本输出。若新旧版本重叠超限，立即返回 `budget`，释放旧快照或驱逐后可重试。
`status()` 同步读取当前版本号、成功发布序号和最近失败信息。重试期间保留上一条错误，发布成功后清除。
`snapshot.attempt()` 标识生成该快照的加载尝试，条目重建后继续递增。尝试和发布序号仅在同一个 Manager 内比较。

直接登记路径时由调用者保证输入版本稳定。GPU 驻留另行验收。

### 通过 Loose 索引加载场景

调用者取得索引字节和由可信渠道提供的 SHA-256 后，在控制域调用
`assets.install_index(bytes, expected_digest)`。检查返回值后再调用
`assets.acquire(scene, profile)` 或 `world.spawn(assets.load_async(scene, profile))`。
`profile` 是影响产物结果的 32 位编号，默认值为 0。读取、删除和驱逐均按变体区分。
索引校验同步执行，产物通过 VFS 按需读取，在数据域校验后只将逻辑载荷交给 Loader。

- 每次安装使用更高的索引代号。索引内的 GUID 和变体组合必须唯一，且不能与直接登记的键冲突。
  同键内容或位置变更、删除后恢复都要求更高的资产版本。未变化的记录沿用驻留对象和在途操作。
- 索引整体校验失败时保留原映射。成功替换时移除新表中缺席的索引项，保留直接登记项。
  若随后读取新产物失败，已驻留的旧快照仍可用，固定新版本的等待者收到失败。
- [内部读取格式](../../engine/src/infrastructure/asset/artifact.cpp)支持 GNIX 第 1 版、GNLA 第 1 至第 3 版。
  整数采用小端，GUID 按 Caors 字节顺序。索引最大 4 MiB、16384 项，规范 VFS 路径最长 4096 字节。
  单文件最大 64 MiB，实际读取仍受 IO 限额约束。前两版整文件读取，每个文件仅接收一个逻辑块，
  Schema 和编码版本均为 1，第 2 版在元数据后增加依赖表，不支持扩展特性。格式尚未对外冻结。
- 完整文件、逻辑内容和块各自使用 SHA-256。逻辑摘要覆盖域标记、类型、Schema、编码、元数据长度与内容、
  第 2、3 版的依赖数量与表内容、块编号与语义、逻辑长度和块摘要。填充和物理位置不参与逻辑摘要，GUID 和变体单独核对。
  第 3 版使用 `GNL3` 域，逻辑摘要在依赖表后还包含块数。112 字节头后依次存储最多 4096 字节的描述、
  依赖表、1 至 16 个 72 字节块表项以及连续数据。块号从 1 递增。打包校验完整物理摘要及所有逻辑块。
  运行时按需读取只校验可信索引中的逻辑摘要、物理范围和请求块的解码摘要，不重算整个文件的物理摘要。
  从待检查的索引本身计算摘要只能测试解析流程，无法证明来源。

### 声明和检查场景依赖

直接登记时在调用 `set_source` 前填写 `source.dependencies`，索引加载时从 GNLA 第 2、3 版读取。
每条记录依次为资产 GUID、预期类型 GUID、变体、要求、持有方式和准备阶段，后四项为小端 32 位整数。
每个来源最多 256 项，目标键不可重复。第 1 版没有依赖表。场景中的普通 Ref 不隐式触发加载。

例如，使用上面的 `assets`、`type` 和 `scene`，先登记另一个场景 `child_id`，再登记需要它的父场景。
父场景首次加载时会等待子场景就绪，后续父快照固定当时的子版本。

```cpp
if (!assets.set_source(child_id, {type, 1, "res://child.json", 4096}))
  return;
asset::source parent{type, 2, "res://parent.json", 4096};
parent.dependencies.push_back({{child_id, 0}, type, asset::requirement::required,
                               asset::binding::pinned, asset::stage::before_decode});
if (!assets.set_source(scene.id(), std::move(parent)))
  return;
auto request = world.spawn(assets.load_async(scene));
```

- `reference` 只允许 `identity + deferred`，逻辑互引合法。`required` 必须在解码前或发布前成功。
  `optional_skip` 允许跳过准备失败的依赖，取消和关闭会终止加载。仅可选 Live 支持延后发起且不等待。
- 等待按声明顺序逐项进行，每次生产有独立的等待节点，等待环返回 `wait_cycle`。
  `identity` 只在准备期间临时持有版本，`live` 建立条目需求，`pinned` 保留具体版本。
  发布前沿真实持有关系检查环，若返回 `retention_cycle` 则保留旧版本。旧快照会继续保有自己的依赖。
- 当前场景解码器只消费本身的字节。依赖用于就绪检查和保活，尚无动态 Loader 请求、固定整份清单的读取会话或基于依赖内容构建的派生数据。
  父场景不会因子场景变化自动重建。停止项目后继续轮询直至排空，释放最后一份快照才会归还它保留的版本预算。

### 共享读取场景块

在控制域使用 `world.spawn(assets.read_chunk_async({id, profile}, 1))` 读取当前登记产物的场景块。
首版仅支持编号 1。同一修订下经过相同容器验证的请求与场景加载共享项目生产者，取消一个 World 不会中止其他等待者。
不同修订重新校验文件。调用者通过 `chunk.view()` 借用字节，跨作用域保存 `chunk.slice(offset, length)` 返回的拥有型切片。

[块缓存](../../engine/src/infrastructure/asset/chunks.cpp)独立于版本预算，默认 64 MiB，最多 256 个在途及缓存槽。
按单块文件长度或流式块的存储长度提前预留，校验后仅复制逻辑载荷，释放 IO 输入。该额度不代表进程实际内存，未覆盖容器和协程开销。
容量不足按最近最少使用顺序驱逐已完成项，无可用额度则返回 `budget`，槽位全部在途则返回 `busy`。
`trim_chunks()` 仅清除已完成的缓存引用，最后一份结果或切片释放后才归还额度。用 `chunk_bytes()` 查看未归还的额度。

### 打开和切换资产包

宿主从可信清单取得包长度、前部索引长度及索引 SHA-256，并提供对应的 GNIX 注册表字节。
先在控制域调用 `assets.open_package(path, descriptor, registry)` 并检查接纳结果。不同 World 可分别等待同一操作。
在控制域协程中处理完成结果，验证失败时不修改现有映射。

```cpp
auto accepted = assets.open_package(path, descriptor, registry);
if (!accepted)
  co_return;
auto observed = co_await accepted->observe();
if (!observed)
  co_return;
const auto& candidate = **observed;
if (!candidate || !assets.install_package(*candidate))
  co_return;
```

- 同一挂载代、规范路径、包描述和注册表摘要共享在途操作，最多同时打开八个不同目标。
  已有固定文件句柄时也可调用 `asset::package::open_async`。候选只读，完成读取后由调用方决定是否安装。
- [GNPK 第 1 版](../../engine/src/infrastructure/asset/artifact.cpp)采用 64 字节头与每项 128 字节的前部索引，
  头部绑定 GNIX 摘要。注册表的 `package://0` 等位置按包内序号解释。每项独立核对身份、变体、类型、
  文件长度和两种摘要，物理区间必须有序且不重叠。每个区间存放一个 GNLA。
  打开时验证索引，读取时校验对应产物。该路径未扫描整包或验证发布者签名。
- 当前一次安装一张全量表，对应一个包、一个多包集合或一组 Loose 文件。成功切换后删除项不会回退到旧包。
  已接纳的读取固定文件子区间，旧版本仍可交付给原等待者。
  如果还需要解析依赖而注册表已切代，返回 `stale`，由调用方重新请求。
  此行为与 [VFS 文件归档](../../engine/src/infrastructure/vfs/package.cpp) 的挂载优先级无关。

### 多包构建和切换

需要分包时在目标编号前加 `--split N`，N 是每个子包的最大资产数。若启用压缩，将 `--deflate` 放在它之前。
例如 `& $assetc --split 1 7 2 msgpack build-2 scene.json physics.json`。
[打包器](../../tools/asset/src/writer.cpp)按 GUID 和变体排序切分，必需依赖在全集上校验，支持跨包依赖。
仍会生成单包和 Loose 输出，整包 256 MiB 上限仍有效。部署多包时只需传递下列文件和可信的清单摘要。

- `manifest.txt` 追加一行 `GNMS1 包数 SHA256`，摘要对应 `assets.gnms`。宿主应通过可信来源取得该行。
- `assets.gnms` 第 1 版包含代号、包数及按序排列的包描述和 GNIX。清单上限 8 MiB，最多 256 个包、合计 16384 项。
- 按数字顺序打开 `part-0.gnpk` 到最后一个子包。通过 World 提交
  `asset::package::open_set_async(manifest, trusted, std::move(files))`。缺包、索引损坏、混代和重复资产键均拒绝整个候选。
  取得成功结果后调用 `assets.install_package(*candidate)`。成功切换只提交索引，具体资产仍在读取时校验。

在项目控制域调用 `assets.collect()` 可扫描一次无需求且没有待完成加载的条目，返回移除条目数，同时清理已完成块缓存。
保留注册表和墓碑。释放实时依赖后新变为空闲的条目可在下次扫描回收。旧包对象随最后一个持有者释放，
快照、切片和已接纳的文件读取按各自的生命周期保活数据。此操作不会删除磁盘文件。

## 文件读取与挂载

无窗口宿主将场景暴露为 `res://` 下的逻辑文件，输入上限为 16 MiB。默认构建通过宿主的同步文件导入创建内存挂载。
如需异步原生文件读取，使用独立构建目录并显式启用 libuv。首次配置需要访问固定源码归档，或在 `vendor/cache/archives` 提供[匹配摘要的缓存](../../cmake/dependencies/libuv.cmake)。

```powershell
cmake -S . -B build/io-uv -DGNEISS_NATIVE_IO=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/io-uv --config Release
ctest --test-dir build/io-uv -C Release --output-on-failure --no-tests=error
```

原生后端仅用于可信目录，允许操作系统解析符号链接。逻辑路径区分大小写，物理文件按宿主规则查找。
打开时保留只读文件描述符和当时的大小。读取按显式偏移提交，单块最多 64 KiB。文件被截短后，跨越新文件尾的读取返回 `truncated`。
单个应用的循环有 4 个执行槽、32 个待处理位置和 64 个文件记录。队列或记录已满时返回 `busy`。
`read_at_async` 和 `read_all_async` 的最后一个可选参数为 `io::priority`，可取 `background`、`normal`（默认）或 `urgent`。
原生后端只对排队中的请求排序，打开文件按普通优先级排队。同级按提交顺序发起。队首被越过八次后优先发起，避免长期饥饿。
调度提示不保证完成顺序，不抢占在途读取。内存和浏览器直接沿用各自的执行方式。
单次逻辑读取上限和动态缓冲总预算默认各为 64 MiB。聚合短读会同时占用中间块和目标缓冲，实际可读大小还取决于预算余量。
关闭项目时停止挂载接纳。应用停止时继续推进完成通知，直至请求、描述符关闭回调和循环排空。
原生构建可在停止后检查 `application::native_close_failed()`。异步关闭提交失败时循环尝试同步关闭一次。关闭回调报告失败时记录错误，不重试可能已复用的描述符。

### 挂载未压缩文件包

将包文件和索引分别打开为 `io::file_handle`。索引也可取自包文件的 `subrange`。
在 Caors 任务中调用 `co_await vfs::package_async(parent, index)`，成功后将结果传给 `mounts.mount(prefix, priority, *provider)`。
保存成功返回的 ID，用于同一张表的 `unmount(id)`。重新挂载相同前缀会产生新 ID。

[内部索引](../../engine/src/infrastructure/vfs/package.cpp)使用 UTF-8 和 LF，首行为 `GNEISS-VFS-1`。
后续每行依次为十进制字节偏移、长度和局部路径，以单个制表符分隔，末行也需换行。
偏移相对父文件起点。索引上限 1 MiB、16384 项。规范化后重名、越界、整数溢出或截断会使整个索引失败。
该格式仅用于仓内只读挂载，不承诺发布兼容性。检查步骤见 [IO 与 VFS 验收](../checklists/io-vfs.md)。

## 浏览器区间读取

使用已激活的 Emscripten、Ninja、Python 3.10 以上和 Chrome。将 CHROME 设为浏览器可执行文件。此专项不需要窗口或 Granit。

```powershell
emcmake cmake -G Ninja -S . -B build/io-web/app -DCAORS_LIBRARY_TYPE=STATIC -DCMAKE_BUILD_TYPE=Release
cmake --build build/io-web/app --target gneiss_browser_io gneiss_ecs_test gneiss_assets_test gneiss_scene_instance_test
node build/io-web/app/tests/integration/caors/gneiss_ecs_test.js
node build/io-web/app/tests/integration/caors/gneiss_assets_test.js
node build/io-web/app/tests/integration/caors/gneiss_scene_instance_test.js
python tests/integration/caors/check_browser.py build/io-web/app --chrome "$env:CHROME"
```

[测试服务](../../tests/integration/caors/check_browser.py)仅绑定本机回环地址。浏览器按轮推进 Caors 执行器，使用同源响应检查 URL 编码、区间、强 ETag、超限拒绝和取消。
Web 内部目标通过 `gneiss_foundation` 在 C++ 编译和链接时启用 `-fexceptions`。
Node 运行 ECS 和资产测试，覆盖单线程播放、双 World 写回及文件提供器抛出异常的失败路径。
[浏览器传输](../../engine/src/infrastructure/io/browser.cpp)仅供单线程主循环使用。清单必须指定文件大小和强 ETag。
跨源 HTTPS 部署须允许 Range 和 If-Match 请求并暴露 Content-Range、ETag、Content-Encoding，禁止重定向和压缩变换。
只接受与请求匹配的 206 响应。上限针对应用实际接收的正文，浏览器内部网络缓冲不在 Wasm 预算中。
专项通过 Application 和 World 推进 Fetch、场景解码和带在途请求的停止。输出中 `sync_ms` 是最长单轮同步耗时，
`gap_ms` 是上一轮结束到下一轮启动的最长间隔，`callback_ms` 是收到响应头到下一轮宿主推进的最长等待时间。
这是同源无窗口验收，发布平台和跨源服务需另验。

## 旧版复现

[旧构建说明](legacy-building.md)适用于隔离前的基线。需要重现完整工程时执行以下命令，目标路径应为空。

```sh
git worktree add --detach ../gneiss-baseline 222eb006c35acf5372461f78580702f62aa140ac
git -C ../gneiss-baseline submodule update --init --recursive
```

使用该工作树内的构建指南。当前仓库的 [legacy](../../legacy/README.md) 只用于查阅和比对。
