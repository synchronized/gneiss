<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Gneiss Editor 当前行为与对象设计

源码基线为 `1933c9dd`，整理于 2026-11-30。本文供重新设计 Editor 行为时使用，描述桌面编辑器当前的生产调用链。下列伪 C++ 省略命名空间、限定符、重载和无关成员，用来说明对象关系。R09 的目标 API 和尚未迁移的目录按此提交的实际形态理解。

## 1. 一次编辑涉及哪几份数据

以“改一个组件、保存、运行”为例。Inspector 将输入转为一条拥有数据的编辑请求。文档接受新版本，本地 World 显示修改后的结果。此时文件仍可处于旧版本。保存成功后，Editor 接受带版本的文件回执。Run 再以工程根目录启动独立进程。Runtime 检视面板随后显示的是该进程经 IPC 发来的对象。

| 状态 | 所有者与身份 | 谁能修改、何时失效 |
| --- | --- | --- |
| 可保存的场景 | `scene_document` 的当前不可变版本。普通作者对象以 UUID 寻址，Prefab 展开节点以实例 UUID 和来源节点 UUID 寻址 | 作者命令提交新版本或撤销至既有修订。另开文档使旧版本回执失去适用对象。 |
| 编辑器内的可交互场景 | `session` 拥有 World，`scene_edit_session` 管一个场景实例。`scene_projection` 保存作者地址到实例对象的关联 | 由文档投影和编辑预览更新。完整重建可使旧场景及实体句柄失效；保存从文档取值。 |
| 磁盘上的作者文件 | 场景 URI、Prefab 来源 URI、材质 URI 各自标识文件 | 文件服务成功写入后才有磁盘结果。来源文件、父场景和材质各有保存边界。 |
| 正在运行的游戏 | Runtime 子进程拥有自己的 World。Editor 持有 `runtime_scene_mirror`；对象定位须结合会话及对象值、generation | 镜像由协议快照更新。远程属性写入发命令、等回执；将结果带回作者场景另走显式编辑命令。 |
| 工作区状态 | 宿主保存面板可见性、布局、焦点、作者选择、Runtime 选择、错误和在途动作 | 布局按工程键经 `user://` 保存；选择、拖动和任务回执各有自己的寿命。它们不进入场景内容。 |

## 2. 文件结构与宿主对象

```text
editor/
  main.cpp                       注册引擎及 IPC 类型，进入 Editor
  application.cpp                工程引导、editor_state、主循环回调、菜单与面板动作
  session.*                      文档、World、加载器和视口的会话寿命
  project/                       工程选择、最近工程、模板、导出和工程 CLI
  documents/                     不可变文档、编辑会话、场景加载与投影
    commands/                    属性/资产/Prefab 命令、历史、来源文件保存
    components/                  组件编辑登记
  viewport/                      本地视口与渲染目标的协调
  ui/viewport/                   相机、拾取、Gizmo 数学和拖动
  ui/panels/                     层级、反射属性、材质、Runtime、资产、控制台
  assets/                        浏览模型、导入、监听、补扫和后台工作
  inspection/                    Runtime 镜像、属性回执、控制台模型
  runtime/                       子进程及启动参数，协议与检视模型之间的适配
    ipc/                         会话、消息路由、收发
protocol/                        两端共用的消息结构及编码
runtime/                         实际运行游戏的宿主进程
```

`editor/application.cpp` 中的 `editor_state` 是理解行为的入口。它把操作连起来，包括按钮启用条件、等待弹窗、保存后运行、关闭工程、作者文件外部变更。只读面板类或 `session` 会漏掉这些决策。以下字段按实际持有或借用关系简写。

```cpp
editor_state {
  app::application* application;          // run_editor 持有，回调期间借用
  unique_ptr<editor::session> session;
  tasks::scheduler scheduler;
  imgui_adapter ui; editor_layout layout;
  document_actions document_actions;
  material_editor_model material_editor;
  console_model console; host::runtime_process runtime;
  runtime_scene_selection runtime_selection;
  function<bool(error&)> pending_file_operation;
  // 启用资产浏览功能时另有 watcher、浏览模型、author_assets、asset_reimports
}
session {
  app::application& application;
  world_owner world; unique_ptr<world_render_binding> binding;
  document_editing editing; scene_viewport viewport; editor_scene_loader loader;
}
document_editing {
  scene_edit_session document; editor_command_history history;
  editor_asset_edit assets; editor_prefab_edit prefabs;
}
```

一个工程工作区有一个活动场景文档、一套场景历史。材质窗口有独立模型和历史。作者层级和运行层级可同时显示，作者对象选择落在 `scene_edit_session`，远程选择由宿主另存。Inspector 优先解析仍有效的 Runtime 选择，再检查作者 Prefab 或普通节点。Scene View 显示本地 World。

## 3. 启动、每帧推进与退出

1. `main` 调用 `create_engine_registry(protocol::register_types)`，成功后把表交给 `run_editor_application`。指定工程时校验根目录的 `gneiss.project.json`；无工程参数时进入 Project Manager，可创建模板工程、打开工程或退出。最近工程记录独立保存。
2. `run_editor` 从工程配置取得资产根、启动场景和环境设置，装配日志、调度器及可写资产挂载，调用 `application::create(config, registry)`。合作执行模式由宿主在 completions 阶段推进调度器；线程池模式由工作线程执行后台工作。
3. 启动系统装配环境、UI 和可用的资产监视功能。`session::initialize()` 用 Application 的表创建本地 World、建立渲染绑定、创建空文档并初始化相机；随后请求打开工程启动场景。首个文档加载期间窗口可以处理事件。
4. 事件阶段接收关闭请求。update 阶段推进进程、文件回执、文档加载、在途命令和 UI；等待文件、Prefab、资产或场景时可以显示对应操作面板并提前结束本轮普通编辑。synchronize 阶段刷新 World 变化、同步渲染绑定、处理拾取。present 阶段组装视图、交给渲染服务；提交背压可以延后呈现。
5. 退出时按 `editor.begin_stop → editor.await_sessions → editor.release_session` 推进。先请求停止子进程和后台任务、取消会话操作并启动布局保存，持续处理未完成工作，再释放 UI、视口目标、编辑内容、绑定和 World。`session::close()` 在编辑仍活动或目标释放遇到背压时可重试。关闭工程可在宿主外层循环回到工程选择。

## 4. 文档、版本与投影的对象结构

```cpp
scene_document_snapshot {
  meta::registry_ref registry; string uri;
  scene_record content;                         // 父场景的作者值记录
  map<string, prefab_document_snapshot> prefabs; // 固定来源内容及保活引用
  ref<const scene> source_asset;
  map<string, render_resource_ref> assets;
}
scene_document {
  version current;                              // owner、state、不可变 content
  weak_ptr<const byte> saved;                    // 最后确认写出的版本身份
  reset(snapshot, saved); make_candidate();
  accept(expected_version, snapshot); checkout(expected, target);
  current(); is_dirty(); mark_saved(written_version);
}
scene_edit_session {
  unique_ptr<scene_document> document;
  scene_projection projection;                   // 对象关联、尝试/成功的修订、结果
  world* world; app::application* application;
  scene_instance scene; entity_id selection; string uri;
}
```

`scene_record` 保存作者内容；Prefab 快照固定当时的来源记录；资产引用负责让所用资源活着。历史重放可以使用当时的来源，即使缓存里已经有新版本。`scene_query_snapshot` 则是一次层级查询产生的普通节点和 Prefab 节点列表。UI 可以读取其中的名称、变换、组件与覆盖标记，下一次写入应重新定位目标。

`version` 同时保有内容和身份；`revision` 只含文档与状态的轻量标识。接受修改需要 expected 仍是当前版本。投影为一次尝试记录 attempted、applied 和错误；只有成功回执的 stamp 与当前版本一致才算同步。已有同步基线、资源身份合适时可对节点、组件、变换和层级做增量更新；需要重建时替换实例。由此产生两个独立问题：文档是否已接受，以及本地 World 是否已经呈现该版本。界面有单独的场景同步诊断。

### 打开或新建场景

`session::open_scene(uri)` 只提交请求。`editor_scene_loader` 的状态为 idle、loading、opened、failed、cancelled；`session::update(scene_changed)` 调用 advance。加载器先请求场景资产，得到固定内容后生成文档快照，组合 Prefab、收集视觉依赖，在所属线程创建候选实例并建立对象关联。视觉资源有单独的批量回执，场景打开与所有视觉内容完成可以是两个时刻。

资产读取、组合或候选实例化失败时，加载器记录错误供 Retry 或关闭面板。已有编辑操作活动时禁止切换。源码中的交接顺序是候选实例准备完成 → 关闭旧 editing → adopt 新实例；若最后的 adopt 出错会卸载新实例。因此不能把早期失败“旧文档保留”的行为扩大成整个切换过程的回滚保证。新建空场景另走 `document_editing::create_empty`，先准备空场景再清理旧历史。

## 5. 作者编辑、撤销和 Prefab

**在 Inspector 修改组件字段。** 反射控件读取当前组件视图，输出拥有数据的 `property_edit`，其中包含属性路径以及新值或替换对象。宿主组成 `component_edit_target`：普通节点用 object UUID，Prefab 用 instance/source UUID，再加组件类型 GUID。提交时重新定位对象与属性，准备描述候选并校验；资源 URI 修改还要经过资产准备。控件持有的字段地址不会跨帧成为写入凭据。

```cpp
// 作者操作入口，省略命名空间
edit_component_description(session, history, world, target, edit, serial);
add_component_description(session, history, object_uuid, type_guid);
remove_component_description(session, history, object_uuid, type_guid);
execute_scene_edit(history, session, label, edit_callback, merge_key);
history.undo(); history.redo(); history.advance_pending();
```

`execute_scene_edit` 先预留历史空间并从当前文档生成候选，捕获选择，然后执行编辑。失败时丢弃候选并尝试恢复预览；没有版本变化时直接结束。成功时准备前后差异、发布候选版本并记录历史。补丁可以记录对象插入顺序、组件增删、属性路径前后值及 Prefab 覆盖变化。文档补丁命令还持有前后修订标识与稳定选择信息。撤销和重做按预期修订还原对应内容，再恢复选择。

历史默认容量为 256。新编辑成功会清除 redo 分支；连续编辑只有满足合并键、版本连续和补丁兼容等条件才合并。异步历史操作有 pending 状态，需要主线程推进，完成前限制再次撤销、清空或移动保存点。`history.is_dirty()` 比较历史游标对应的状态，场景“Modified”和离开文档确认读取的是 `scene_edit_session::is_dirty()`。两个信号各自有消费者。

**拖动 Gizmo。** 开始时保存选择和基线版本，拖动中将世界变换换算为父节点下的局部变换，更新预览并记住预览版本。释放时重新核对稳定身份、原节点及版本；值未变则恢复基线，有变化则回到基线后把最终变换作为一条作者命令提交。一次拖动可以预览多帧、撤销一步。

**Prefab 实例。** 场景持有来源和本实例的覆盖。显示的有效节点由来源与覆盖组合得出。编辑来源节点时按实例、来源节点、组件与属性路径定位；可添加、移除或恢复组件，也可恢复单条覆盖或整个实例。以下动作的磁盘副作用不同。

| 意图 | 成功后的作者结果 | 重要边界 |
| --- | --- | --- |
| 放置、刷新、移除实例 | 通过 `editor_prefab_edit` 准备资源并更新文档和本地实例 | request 后逐帧 advance，UI 根据 preparing、assets、constructing、cleanup、finished 显示状态，只有允许的阶段才可取消。 |
| 恢复来源值或覆盖 | 从冻结来源计算父场景变更，缺少资源时先准备，完成后进入作者历史 | 恢复操作本身不写来源文件。 |
| 将覆盖应用到来源 | 准备来源和父场景候选，先安全写单个 Prefab 来源，回执成功后再接纳文档并建立历史边界 | 其他实例可能受影响。来源文件已经写入时，后续内存步骤失败不能撤销磁盘副作用；父场景仍有自己的保存点。 |
| 将子树创建为 Prefab；解包实例 | 创建需要新来源身份并将父场景改为实例；解包按来源到目标 UUID 的映射展开为普通作者节点 | 选择需从旧身份恢复到新身份。一次父场景撤销不能被解释为任意多文件写入事务。 |

## 6. 保存、未保存确认与外部改动

```cpp
scene_edit_session::begin_save(files, uri, write_mode, receipt);
// receipt 持有 scene、version、uri、实际写出文本、status、complete
scene_edit_session::accept_save(receipt);
document_actions.request(action, dirty);
document_actions.saved(operation);  // 写入成功后返回一次待执行动作
document_actions.discard(); document_actions.cancel();
```

1. 保存从作者文档编码当前版本，向文件服务提交单文件安全写入。请求已受理时，URI、保存点和后续动作仍待确认。
2. 文件回调填充回执，宿主在 update 中读取。只有匹配场景的成功回执才能被接受。若写出 V1 期间文档变成 V2，文件代表 V1，V2 仍是 dirty。宿主仅在文档确实干净时同步历史保存点，并可把成功写出的原始字节交给作者文件监视器。
3. 新建、打开、关闭工程、退出经 `document_actions` 处理。干净文档可直接执行；脏文档只记录待执行意图。保存失败保留待办，Discard 继续原动作，Cancel 留在当前文档。Save and Run 另由宿主维护延续动作，须等保存成功。
4. Scene/Prefab 外部变更由 `author_asset_service` 异步读取指纹，`author_asset_monitor` 将观察结果分为 changed、applied、failed、conflict 等。文档脏时显示冲突；自身成功保存用实际写出的内容建立基线，以免把文件通知误认成外部编辑。监听溢出或丢事件时可以请求补扫。

## 7. 视口与输入路由

默认工作区有 Scene Hierarchy、Scene View、Inspector、Asset Browser 和 Console。Hierarchy 的普通节点支持创建、复制、重命名和删除；键盘动作检查面板焦点及文本编辑状态。材质窗口拥有焦点时，有自己的保存与撤销路径。面板可见性和停靠布局由 `editor_layout` 按工程键异步读取或保存，读取回执在 ImGui 帧开始前应用。

`scene_viewport` 拥有编辑相机、渲染目标 RID、目标尺寸、待释放目标、Gizmo 拖动与拾取状态。UI 按面板可用区域和 framebuffer scale 求像素尺寸并调用 resize；遇到背压可继续显示旧图像，并保持显示比例。编辑相机提供视角，聚焦选择读取本地对象世界变换。`session::append_views` 加入场景视图，在离屏目标与窗口均有效时再加入用于窗口合成的视图。

一次点击先进入 `select_at`，再由同步阶段在渲染绑定更新后提交 GPU pick。回执应用前复核文档修订、原选择、目标、尺寸和视图；若其中发生变化就丢弃。背景命中清空选择，已失效的非零对象命中保留原选择。Gizmo 正在操作或等待释放期间会取消拾取，防止拖动结束的那次鼠标事件误选其他对象。

## 8. 资产、材质与工程操作

启用资产浏览功能时，宿主区分源资产重导入和作者 Scene/Prefab 文件变更。前者产出构建结果，后者可能与尚未保存的编辑冲突，两者使用不同的监听和处理路径。

```text
源文件变化或用户导入 → watcher / 导入意图 → asset_background_worker
  → 去重、稳定性检查、导入或构建 → 主线程 poll_events / poll_browser
  → 刷新浏览模型；将已提交输出通知 Runtime

作者 Scene/Prefab 文件变化 → author_asset_service → 指纹与当前 dirty 状态
  → 自身保存基线 / 外部变更 / 冲突 → 宿主决定刷新或报告
```

后台 worker 服务于单个工程，接收 `notify`、`import_asset`、`build_material`、`request_rescan` 等意图。后台任务不接触 UI、文档或 Runtime；结果回到宿主线程后才更新面板和发布资产修订。队列有容量、去重与防抖，补扫有预算；失败、无变化、成功和需要重启是不同结果。浏览器刷新完成不证明运行进程已应用新内容。

`material_editor_model` 单独持有 URI、注册表、current/saved/pending 描述快照、文件基线、保存回执和历史。主要入口为 `open(uri, content)`、`set_value(path, value, serial)`、`replace_object`、`undo/redo`、`discard`、`begin_save(files)`、`advance()`。保存期间限制丢弃或切换。advance 确认成功保存后，宿主安排材质构建，成功事件携带持久 GUID，再通知运行进程。保存、构建、运行时重载是三个可分别失败的步骤。

工程层读取和校验项目配置，管理最近工程，按模板创建项目。打包/导出按构建 profile 准备 Runtime 依赖与资产，可选择 ZIP 并返回构建统计；桌面宿主用单独的 package 子进程跟踪打包。项目管理、打包、运行游戏和场景保存各自报告结果。

## 9. Play、远程检视与写回

子进程从启动到退出的调用链、场景采样范围和同步失败处理见 [Runtime 当前设计](runtime-current-design.md)。

**启动与控制。** `inspect_runtime_launch(document, project_root, out)` 返回 blocked、requires_save 或 ready。未打开文档或缺少工程根目录时阻止启动；场景脏或尚无 URI 时先保存。ready 的 `runtime_launch_request` 携带工程根目录。子进程按工程配置从磁盘启动；对已连接 Runtime 切换场景则有独立的 `load_scene(uri)`。两条操作的输入不同。

```cpp
host::runtime_process runtime(registry, &console);
runtime.start(executable, request);
runtime.update();                         // 主线程反复推进连接、消息与进程状态
runtime.request_pause(); runtime.request_resume(); runtime.request_stop();
runtime.scene_mirror(); runtime.statistics(); runtime.console();
runtime.request_property_write(key, expected_revision, value);
runtime.property_edit(key);                // 查询命令回执
runtime.publish_asset_revision(uris); runtime.asset_reload_status();
```

进程控制状态包括 stopped、connecting、running、paused、stopping、failed。发出 Stop、收到 shutdown complete 和进程实际退出是不同观察点。场景加载和资产修订各有进度、取消或重试入口；工具栏通过连接状态和协议支持能力决定可用操作。控制台汇总本地日志、Runtime 输出及协议日志，远程统计按会话匹配显示。

**查看对象。** Runtime 将场景编码为带 session、sequence、分片信息的全量或增量批次。Editor 协议适配层将其交给 `runtime_scene_mirror::apply`，收齐批次后处理 upsert/remove，向 UI 提供节点数组。镜像检查序号和会话，发生缺口需要完整快照。远程层级显示对象 ID、父 ID、作者 UUID 或 Prefab 身份、局部变换和组件。镜像重置后旧选择必须重新解析。

**修改远程属性。** key 包含远程对象的 value/generation、类型 GUID 和字段 ID。请求带会话、命令 ID、expected_revision 及新值。`runtime_property_edits` 维护 pending、applied、rejected、timed_out、disconnected。成功回执包含实际 revision 和 canonical_value。UI 可据此解释“请求已接受”或“目标值已被别处修改”。对象镜像仍由后续快照更新。

**显式带回作者场景。** 已有入口 `apply_runtime_transform_to_author(session, history, runtime_node)` 用作者 UUID 或实例/来源 UUID 对定位对应节点，把局部 Transform 记成可撤销的作者操作。缺少可定位的作者身份时无法执行。远程属性写入本身不会修改作者场景文件；当前这个入口只涵盖 Transform。

## 10. 用行为核对重设计

### 一个完整例子：同一个 Transform 在三个窗口动作中的去向

假设磁盘上的场景版本为 V0，普通作者节点 A 的局部 X 为 0，Editor 已打开该场景。

1. 在 Scene View 把 A 拖到 X=3 并松开。当前文档和本地视口呈现 3，场景显示 Modified，磁盘仍为 0。Undo 可以一步回到拖动之前。
2. 按 F6。宿主检查文档后给出保存再运行的路径。用户取消时不启动进程；用户同意后，先保存场景。只有文件回执成功，才用工程根目录启动 Runtime。若要让 A 出现在 Runtime 中，运行进程必须实际加载包含 A 的场景；Run 请求本身没有传递当前视口或场景快照。
3. 在 Scene Hierarchy 选择 Runtime 下对应节点。Inspector 现在解释的是远程选择。即使一次远程修改后的值已经显示为 5，作者文档与磁盘中的 A 仍为 3。只有收到含稳定作者身份的节点并执行 Apply Runtime Transform，才产生一条新的作者命令，使作者文档变为 5；磁盘仍待再次保存。若目标在此期间被作者删除，身份查找失败，不能把结果应用到后来复用运行句柄的节点。

### 输入路由中容易被重设计改变的行为

| 输入 | 当前条件与去向 |
| --- | --- |
| Ctrl+N、Ctrl+O、Ctrl+Shift+S | 材质窗口未取得相应焦点时走场景新建、打开、另存。新建和打开要经过未保存动作协调。 |
| Ctrl+S | 场景 Inspector 的保存分支要求文档打开、材质未取得焦点；材质编辑有自己的保存处理。 |
| F2、Ctrl+D | 层级树有焦点、未输入文本且作者选择可编辑时，进入重命名或复制。 |
| F6、F7、F8 | Runtime 空闲时请求启动；运行或暂停时切换 Pause/Resume；活动时请求 Stop。状态变化通过后续进程与协议更新确认。 |
| Scene View 单击与 Gizmo 拖动 | 先按面板图像区域换算位置。拖动及等待释放期间由 Gizmo 消费交互，其余点击可提交拾取。 |

### 行为与回归入口

| 用例 | 可观察结果 | 仓库中可复核的用例文件 |
| --- | --- | --- |
| 打开第二个场景，资源读取失败或用户取消 | 显示本次加载结果；候选准备阶段的失败保留旧文档。切换成功后旧选择和历史不再适用 | `editor_scene_loader_test.cpp`、`editor_session_test.cpp` |
| 改属性、撤销，再回到已保存版本 | 作者内容与选择按命令恢复；当前版本决定场景是否显示 Modified | `author_property_edit_test.cpp`、`scene_document_versions_test.cpp`、`editor_command_history_test.cpp` |
| 写文件期间又编辑，或切换文档后才收到旧回执 | 保存点对应实际写出的版本；过时回执不能把新文档标为已保存 | `editor_save_test.cpp`、`document_actions_test.cpp` |
| 拖动 Gizmo 多帧，同时产生延迟拾取回执 | 拖动最后只提交一次有效变换；视图或文档已变化的命中被丢弃 | `transform_gizmo_drag_test.cpp`、`scene_picking_test.cpp` |
| 恢复 Prefab 覆盖、应用到来源、解包再保存 | 三者分别改变覆盖、来源文件、作者对象结构；需按各自边界检查磁盘和历史 | `prefab_author_operations_test.cpp`、`lantern_prefab_authoring_workflow_test.cpp` |
| 外部改文件时文档已脏，或材质保存后构建失败 | 作者变更进入冲突处理；材质保存和派生构建各有结果 | `author_asset_monitor_test.cpp`、`material_editor_test.cpp`、`asset_workflow_test.cpp` |
| Runtime 丢失增量、拒绝过期写入、运行中关闭工程 | 镜像请求重新同步；写入有失败终态；退出流程处理子进程和在途任务 | `runtime_scene_mirror_test.cpp`、`runtime_property_edits_test.cpp`、`runtime_stop_failure_test.cpp` |

这些用例文件位于 `tests/editor/`，用于定位现有实现与回归覆盖。讨论新行为时，可以用三个问题明确改动范围：**用户动作修改哪一份权威数据？界面在哪一个回执后报告成功？如果该回执到达前用户撤销、换文档或关闭工程，结果应归谁处理？**
