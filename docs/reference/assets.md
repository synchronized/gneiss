<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 项目资产与版本读取

[无窗口宿主](../../runtime/app/headless/main.cpp)将单份场景输入登记到项目的 [Asset Manager](../../engine/include/gneiss/infrastructure/asset/manager.h)。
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
- 一次 `status()` 同时返回已发布的 `current_revision`、目标版本 `target_revision` 和该目标最近的尝试编号 `target_attempt`。
  重试期间保留上次失败，比较 `last_error->attempt` 和 `target_attempt` 可区分同一版本的不同尝试。
  发布成功清除错误。移除或关闭后两个目标字段归零，已取得的快照仍有效。
- `remove` 使已有 Handle 停止提供快照。同一 GUID 重新登记时建立新条目。删除前接纳的固定版本等待者可以收到旧结果，旧结果不能再次发布。
- 应用停止后继续推进清理。存活的 Handle 无法再取得新快照。已经取得的 CPU Snapshot 独立保活数据、预算凭证和注册代。

当前登记场景记录与物理材质的 JSON 和 MessagePack 读取，按 GUID 和结果变体共享 CPU 版本。默认版本预算 64 MiB，按固定大小的原生数据计费，IO 缓冲另计。
控制域在发起读取前尝试预留固定大小的版本输出。若新旧版本重叠超限，立即返回 `budget`，释放旧快照或驱逐后可重试。
`status()` 同步读取当前版本号、成功发布序号和最近失败信息。重试期间保留上一条错误，发布成功后清除。
`snapshot.attempt()` 标识生成该快照的加载尝试，条目重建后继续递增。尝试和发布序号仅在同一个 Manager 内比较。

直接登记路径时由调用者保证输入版本稳定。GPU 驻留另行验收。

## 通过 Loose 索引加载场景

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

## 追踪跨帧加载

在控制域给 `asset::manager` 设置显式的 Caors 捕获。默认关闭，独立于 Tracy 构建选项。
例如在启动两个 World 的加载前调用以下代码。缓冲容量以事件条数计。

```cpp
auto buffer = std::make_shared<caors::trace_buffer>(256);
auto session = buffer->start();
if (session)
  project.assets().set_load_trace(buffer, session);
```

按正常流程提交请求和推进宿主。等目标请求结束后，在项目关闭前封存结果。
`set_load_trace()` 只解除后续生产的追踪。在途操作保留原缓冲和会话，后加入同一生产的等待者也沿用原会话。
中途封存会保留未完成标志，迟到事件不能写入重新开始的捕获。

```cpp
project.assets().set_load_trace();
if (session && buffer->stop(session)) {
  std::vector<caors::captured_event> events(buffer->snapshot(session, {}));
  if (buffer->snapshot(session, events) == events.size()) {
    // 检查 buffer->dropped() 的增量及每条记录的 incomplete 后再分析。
  }
}
```

同一引擎实例内按捕获会话和 `context.trace` 分组。`context.correlation` 是管理器内的 Attempt，
可与成功快照的 `attempt()` 或失败记录核对。`span` 标识组内区间，`parent` 指向所属区间。
切勿跨管理器单独用 Attempt 合并。每次生产独立编号，已驻留命中与查找失败不创建生产区间。

| 记录 | 含义 |
| --- | --- |
| `asset.production` | 生产至发布判定。终态为 published、failed、superseded、closed 或 rejected。旧目标仍可交付给原等待者 |
| `asset.read` 和 `asset.io.*` | 加载侧读取阶段，以及打开、整读、头部、前缀或块请求的逻辑等待。包含排队与恢复时间，不能据此计算物理设备耗时 |
| `asset.decode` 和 `asset.candidate` | 同步解码和生成候选的时间点。后续校验和依赖仍可能导致失败 |
| `asset.wait` 和 `asset.wait.*` | 每次等待在途生产的 load_async 各有一个区间。ready、failed、cancelled 或 abandoned 表示取得结果、生产失败、等待取消或未返回即销毁 |

缓冲满、竞争和跨会话迟到可能导致丢失。只在同一时钟内比较端点，重叠区间不能相加。
在原生构建目录运行 `tests/integration/caors/gneiss_profile_test --trace` 可导出双 World 的 CSV，
起止时间为相对首条记录的纳秒数。完整用例见[场景探针](../../tests/engine/scene/profile.cpp)和[资产测试](../../tests/engine/asset/assets.cpp)。

## 声明和检查场景依赖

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
  发布前若已准备的 `live` 条目被移除，必需依赖返回 `removed`，`optional_skip` 跳过该条目。
  同键重新登记的条目不会接替本次准备已取得的绑定。
  发布前沿真实持有关系检查环，若返回 `retention_cycle` 则保留旧版本。旧快照会继续保有自己的依赖。
- 当前场景解码器只消费本身的字节。依赖用于就绪检查和保活，尚无动态 Loader 请求、固定整份清单的读取会话或基于依赖内容构建的派生数据。
  父场景不会因子场景变化自动重建。停止项目后继续轮询直至排空，释放最后一份快照才会归还它保留的版本预算。

## 查询固定版本的块大小

`snapshot.chunk_size(id)` 按从 1 开始的块号返回目录中的存储字节数 `stored` 和解码字节数 `decoded`。
查询不发起读取，也不占用块缓存。快照没有流式目录或块号越界时返回空。换包后旧快照仍读取原目录。

## 共享读取场景块

在控制域使用 `world.spawn(assets.read_chunk_async({id, profile}, 1))` 读取当前登记产物的场景块。
首版仅支持编号 1。同一修订下经过相同容器验证的请求与场景加载共享项目生产者，取消一个 World 不会中止其他等待者。
不同修订重新校验文件。调用者通过 `chunk.view()` 借用字节，跨作用域保存 `chunk.slice(offset, length)` 返回的拥有型切片。

[块缓存](../../engine/src/infrastructure/asset/chunks.cpp)独立于版本预算，默认 64 MiB，最多 256 个在途及缓存槽。
按单块文件长度或流式块的存储长度提前预留，校验后仅复制逻辑载荷，释放 IO 输入。该额度不代表进程实际内存，未覆盖容器和协程开销。
容量不足按最近最少使用顺序驱逐已完成项，无可用额度则返回 `budget`，槽位全部在途则返回 `busy`。
`trim_chunks()` 仅清除已完成的缓存引用，最后一份结果或切片释放后才归还额度。用 `chunk_bytes()` 查看未归还的额度。

## 打开和切换资产包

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

## 多包构建和切换

需要分包时在目标编号前加 `--split N`，N 是每个子包的最大资产数。若启用压缩，将 `--deflate` 放在它之前。
例如 `& $assetc --split 1 7 2 msgpack build-2 scene.json physics.json`。
[打包器](../../tools/asset/src/writer.cpp)按 GUID 和变体排序切分，必需依赖在全集上校验，支持跨包依赖。
分包前用原包描述校验 GNPK 长度和前部索引摘要，再按包头绑定的摘要校验 GNIX。
混用 Loose 注册表或其他代的注册表会使分包失败。子包内容从逐项校验的 GNLA 产物生成。
仍会生成单包和 Loose 输出，整包 256 MiB 上限仍有效。部署多包时只需传递下列文件和可信的清单摘要。

- `manifest.txt` 追加一行 `GNMS1 包数 SHA256`，摘要对应 `assets.gnms`。宿主应通过可信来源取得该行。
- `assets.gnms` 第 1 版包含代号、包数及按序排列的包描述和 GNIX。清单上限 8 MiB，最多 256 个包、合计 16384 项。
- 按数字顺序打开 `part-0.gnpk` 到最后一个子包。通过 World 提交
  `asset::package::open_set_async(manifest, trusted, std::move(files))`。缺包、索引损坏、混代和重复资产键均拒绝整个候选。
  取得成功结果后调用 `assets.install_package(*candidate)`。成功切换只提交索引，具体资产仍在读取时校验。

在项目控制域调用 `assets.collect()` 可扫描一次无需求且没有待完成加载的条目，返回移除条目数，同时清理已完成块缓存。
保留注册表和墓碑。释放实时依赖后新变为空闲的条目可在下次扫描回收。旧包对象随最后一个持有者释放，
快照、切片和已接纳的文件读取按各自的生命周期保活数据。此操作不会删除磁盘文件。
