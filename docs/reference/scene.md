<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# Scene 与 Prefab 实例化

[对象图](../../engine/include/gneiss/resource/scene/graph.h)用 `scene_asset` 表达多根场景，用
`prefab_asset` 表达单根模板。原来的 `scene_record` 仍只为版本和网格引用提供读写，
原 `assetc --init` 的场景输入格式保持不变。新对象图使用独立的稳定类型 ID。

1. 每个对象以实例路径和对象 GUID 定位。组件记录包含对象内唯一的实例 GUID、组件类型和
   由描述计划采集的 `caors::value`。在同一对象上不能重复安装同类型组件。应用启动时由 Caors
   注册数学记录，宿主为 `caors::transform` 增加持久化组件能力。其他类型由项目注册。
2. 向[合成入口](../../engine/include/gneiss/resource/scene/resolver.h)提供同一快照下的 `prefab_library`。
   `resolve_scene(object_graph, library)` 与 `resolve_prefab(ref, library)` 先展开 Base 和嵌套实例，
   再按顺序重放当前文档的覆盖。Variant 保留来源身份，实例增加外层路径。对象的 `links` 以
   槽 GUID 定位，目标组件 GUID 为空表示引用对象。内部地址随实例加前缀，外层绑定使用外层文档地址。
   展开环、缺失源、失效覆盖、悬空引用都会拒绝合成。普通引用允许互指。
   支持 Caors 属性值替换、引用绑定和[结构覆盖](#结构覆盖)。路径禁止位置下标。失败返回首个诊断，原文档保留。
   诊断时传入可选的第三参数 `&report`（`scene::replay_report`）。每次调用清空旧报告。
   `object_graph::prefab_instances` 的每个 `prefab_instance_record` 持有自己的 `overrides`。
   操作目标和重挂父地址相对该实例解析，实例的 `placement` 使用外层地址。
   `bind_reference::origin` 只影响绑定值。默认的 `reference_origin::local` 从所属实例解析，
   `reference_origin::document` 从声明该覆盖的文档根解析。文档级操作的两个基准重合。
   例如 Prefab P 内实例 X 的覆盖绑定到 `[]/C`，将 P 作为 Y 放进场景后，
   local 指向 `[Y,X]/C`，document 指向 `[Y]/C`。目标缺失时报告引用冲突，不尝试其他基准。
   本地对象、Base 和跨实例操作保存在 `object_graph::overrides`，使用文档地址。
   默认按实例声明顺序重放各实例覆盖，再执行文档操作。需要交错时，`override_order`
   必须恰好列出全部操作 ID 一次，并保持每个持有者内部的顺序。
   `dependencies` 只能引用同一文档内在前的操作 ID。重复 ID 的操作全部拒绝。
   按模板来源、嵌套实例路径和操作 ID 定位 applied、already_satisfied、conflict 或 dependency_failed。
   同一文档内独立操作继续，存在冲突时整图拒绝交付。基础模板失败或预算耗尽时终止展开。
   合成预算由全部展开层共享。复制对象图时按对象、组件和链接数量计费，属性和引用查找按实际
   扫描的组件数计费。父对象和顺序均未改变的 `hierarchy_attachment` 不复制候选图。
   大量组件或链接叠加频繁结构修改时可能返回 `limit`，不会交付部分场景。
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
6. 提交后用 `find` 按规范地址查询对象或组件。声明对象持有的相对引用用
   `resolve(data, declaring, document_path, object_reference{origin, address})` 查询。
   `local` 以声明对象的实例路径为基准，`document` 以调用方提供的声明文档路径为基准。
   例如上文的声明对象为 `[Y,X]/A`，声明文档路径传 `[Y]`，只有场景文档才传空路径。
   路径必须是声明对象路径的前缀。运行时无法从合成图推断原始声明层，调用方须保留这个上下文。
   未知基准、错误路径前缀、声明对象失效或目标缺失均返回空实体。
   `bind_reference::object()` 返回带基准的对象引用副本，不包含组件身份。
   已合成的覆盖直接查绑定，避免把覆盖目标路径误当成值的声明作用域。
   `bound(data, from, slot)` 查询自动绑定的目标实体和可选组件戳。绑定处于实例索引中，不写入业务组件字段。
   同型组件删除重装后旧组件地址失效。`authored_roots` 返回仍属于实例的原始根。
   在 Game 域的结构安全点调用 `instance::admit(data)`，失败时放弃任务。按值持有返回的
   `activity` 至访问结束，响应 `token()` 的停止请求。该机制只追踪显式接纳的任务。
   Scene 以实例 ID 作为 ECS 分组键，`data.group(entity)` 查询当前归属。只有 Scene 解释实例身份和任务接纳。
   在结构安全点调用 `try_unload(data)` 停止接纳，通知该实例的访问者退出。返回 `draining` 时
   驱动 World 任务，随后重试。返回 `released` 表示当前成员已移除，已迁出的对象保留。
   `invalid` 表示 World、成员或结构窗口不可用。`unload` 仅在本次释放成功时返回真。
   在系统执行、组件借用或命令回放期间调用 `try_unload` 会返回 `invalid`，保留原接纳状态和访问者。
   所有副本共享接纳状态，回放替换时旧实例仍有访问者或已开始卸载都会拒绝替换。

7. 用 `prepare_replacement(project, world, graph, old)` 准备整实例替换，提交方式与新增相同。
   若新场景或 Prefab 需要异步加载，调用 `prepared::replace_async(project, world, ref, old, profile)`。
   在 Game 域传入同一 World 已提交的旧实例，默认目标编号为零。准备期间旧实例仍可接纳任务。
   任务成功表示候选已入队。可在回放前通过候选的 `cancel()` 取消替换。
   推进 World 后检查候选的 `status()`，仅 `committed` 表示已完成替换。
   回放时检查旧成员仍在，验证候选矩阵和激活结果后才移除旧成员。取消、失败或重复替换不会移除其他实例。
   已提交的实例身份保留在回执中，存活性通过对象查询判断。

首版运行入口只接纳非空展开图，最多 65,536 个对象、262,144 个组件和 64 层实例路径。
宿主为层级变换登记 Caors 的 `vec3`、`quat` 和 `transform`，项目扩展应避免重复登记。
组件描述需要能默认构造、由冻结计划恢复并移入候选。对象的名称与启用标记存入 `object_info`，
系统按需读取。外部模板和 Variant 在合成阶段处理，作者文档的迁移应在合成前显式完成。
[集成测试](../../tests/engine/scene/scene_instance.cpp)展示构造记录、两种编码和两条提交路径。

## 结构覆盖

每条操作使用独立 ID。新增对象后再安装组件时，在 `add_component` 的 `dependencies` 里写入
`add_object` 的操作 ID。若新版本模板已有同一身份，新增会返回 `identity`，依赖操作会跳过，
避免修改模板中原有的对象。调用方须显式声明依赖，合成器不会推断依赖或重新排序。

| 操作 | 行为与失败条件 |
| --- | --- |
| `add_object` | 用 `target.object_id` 在当前作用域内新增对象，目标实例路径必须为空。向某实例新增对象时，将操作放入该实例的覆盖。 |
| `move_object` | 设置父地址及兄弟位置。形成环时拒绝，Prefab 必须保留单根。原有 `hierarchy_attachment` 仍按数值顺序重挂。 |
| `remove_subtree` | 连同重放时的全部后代删除。保留对象仍引用该子树，或实例根被删但仍有成员挂在子树外时拒绝。完整删除后释放实例身份。 |
| `add_component` | 携带完整组件记录，参与 Schema 捕获和迁移。实例 ID 冲突返回 `identity`，同类型重复返回 `component_duplicate`。 |
| `remove_component` | 通过对象内实例 GUID 定位，组件缺失返回 `missing`，仍被引用返回 `reference`。 |
| `add_prefab_instance` | 在当前作用域展开指定模板，使用同一模板库和展开预算。冲突不会占用实例身份。 |
| `move_prefab_instance` | 按实例身份重挂实际根，保留内部对象地址和绑定。 |
| `remove_prefab_instance` | 移除该实例路径下的所有成员，包括已重挂的成员。先重挂外部子节点并解除外部引用，否则拒绝。 |

实例操作的 `target` 使用所属作用域路径，末尾 GUID 表示实例。例如 `{{X}, Z}` 指向 X 内的 Z。
新增时路径为空，嵌套新增放入外层实例的覆盖。依赖新增实例的后续操作使用该实例的路径和来源对象 GUID。

新增和移动共用 `move_object` 的位置规则。`first`、`last` 不带锚点，默认放在最后。
`before`、`after` 需要同父的兄弟对象地址或 `prefab_instance_address`。实例锚点在每次展开时
定位该实例的实际根对象。找不到锚点返回 `anchor_missing`，锚点指向自身或不同父级返回
`invalid_anchor`。合成时只对目标兄弟组重新编号，作者文档保存原始位置意图。

### 身份序列覆盖

`property_override::action` 接受完整替换值或下列结构操作。结构操作的 `path` 指向身份序列，
元素 GUID 只在该序列内有效。替换单个元素或它的字段时，在路径中使用 `caors::identity_step`。

| 操作 | 回放规则 |
| --- | --- |
| `insert_element` | 保存元素 GUID、内容和锚点。重复身份返回 `identity`，文档捕获时按元素 Schema 检查内容。 |
| `remove_element` | 按 GUID 删除。序列存在但元素已不存在时记为 `already_satisfied`，保留删除意图。 |
| `move_element` | 按 GUID 移动，目标不存在返回 `missing`。计算新位置时先排除被移动元素。 |

`caors::sequence_anchor_kind::begin` 和 `end` 不带相对身份，`before` 和 `after` 必须指定另一元素。
每次回放根据当前序列计算位置。锚点缺失返回 `anchor_missing`，自引用返回 `invalid_anchor`。
后续操作以新增元素为目标或锚点时，在 `dependencies` 中列出新增操作 ID。

```cpp
using namespace gneiss::scene;
using kind = caors::sequence_anchor_kind;
property_override insert{component_id, path, insert_element{{new_id, content}, {kind::before, anchor_id}}, type};
property_override move{component_id, path, move_element{new_id, {kind::end}}, type};
property_override remove{component_id, path, remove_element{new_id}, type};
```

结构操作通过 `revert_overrides` 按 ID 撤销，不参与属性写回。直接调用 `resolve_scene` 时输入为
无 Schema 的对象图，持久化前须使用 `capture_document` 或读取并迁移已有作者文档。

## 查询覆盖与扫描引用

批量检查属性时，调用 `resolve_overrides(docs, owner)`，在同一份只读快照上反复调用
`query(address)`。地址由当前文档的规范对象地址、组件实例 GUID 和 Caors 逻辑路径组成。
空路径查询整个组件。单次查询也可用 `query_override(docs, owner, address)`，每次调用都会重新合成。

```cpp
auto snapshot = gneiss::scene::resolve_overrides(docs, owner);
if (!snapshot) {
  return caors::unexpected{snapshot.error()};
}
for (const auto& address : fields) {
  auto info = snapshot->query(address);
  if (!info) {
    return caors::unexpected{info.error()};
  }
  show_property(address, *info);
}
```

快照独立持有候选对象图和回放记录。源文档修改后，重新调用 `resolve_overrides` 获取新快照。
只读查询可以并发执行，移动或销毁快照前须结束读取。`objects()` 和 `diagnostics()` 返回借用视图，
查询返回的 `override_info` 可独立保留。索引在回放中按组件和路径生成，不写入存档。

当前层普通冲突让 `has_conflicts()` 返回真，独立操作继续回放。通过 `diagnostics()` 查看来源、
实例路径、操作 ID、状态及失败原因，属性操作失败时还可查看 `failed_path`。
来源层无法合成、结构无效或预算耗尽时返回错误。含冲突的候选图仅供检查，正式加载和 Cook
仍使用严格的 `resolve_scene` 或 `resolve_prefab`。

| 状态 | 含义 |
| --- | --- |
| `local` | 当前文档声明或成功添加的组件，或当前层插入的元素及其内部值 |
| `ancestor` | 上级路径有完整替换，`owner_path` 指向最近的上级覆盖 |
| `direct` | 当前路径有显式替换，即使值与模板一致 |
| `partial` | 当前路径下有子级替换或序列结构操作，也用于按身份查询已删除的元素 |
| `inherited` | 该路径继承来源值 |

`has_conflict` 独立报告相关操作的冲突或依赖失败。例如某实例的 `translation.x` 被显式替换，
则该字段为 `direct`，`translation` 为 `partial`，另一实例的同名字段仍可为 `inherited`。

实例、子树或组件成功删除后，旧操作仍保留在文档和回放记录中。复用同一地址时，
属性状态和按路径撤销仅考虑本次创建后的覆盖。删除失败时原索引保持有效。

`scan_references(objects, generation)` 接收已展开的图。结果的 `links` 记录来源对象、槽和规范目标，
`components` 逐次记录来源组件地址及 Caors 描述中的领域引用，保留重复目标及各自路径。
扫描不加载资产，不猜测普通 GUID 的含义，也不遍历未展开的作者覆盖。悬空链接、未知组件或描述扫描
失败时不返回结果。领域与目标类型 ID 只在当前 runtime 有效。

## 复制、解除与提取 Prefab

`scan_author_references(doc)` 不展开模板，返回作者文档显式记录的父边、链接、覆盖目标和排序锚点。
地址相对当前文档，记录保留声明者、操作 ID 和链接基准。实例目标和实例锚点的末尾 GUID 表示实例。
该入口不遍历资产依赖或组件内部值。扫描实际组件中的领域引用请对合成结果调用 `scan_references`。

编辑入口接收同一注册代下的文档快照，成功后用返回的 `documents` 整体替换内存快照。
`remap` 给出所属文档内的对象地址变化。`dependent_remaps` 按文档 GUID 给出上层使用点的地址变化。
仅处理调用方提供的文档，须包含完整来源链。未提供的其他文档不会被搜索或更新。

- `duplicate_instance(docs, owner, instance, copy, generation)` 使用调用方提供的新实例 GUID。
  复制实例自身及指向它的文档覆盖，为副本操作分配新 ID，同步更新内部依赖和交错顺序。
  来源对象、内部实例和组件身份保持不变。指向外部的链接仍指向外部对象，外部链接仍指向原实例。
- `unpack_instance(docs, owner, instance, generation)` 递归展开来源模板并分配新的本地对象 GUID。
  所属实例的覆盖转为文档覆盖，保留操作 ID 和回放次序。父边、链接、覆盖目标和锚点同步迁移。
  实例移动和实例锚点转换为对实际根对象的移动和锚定。解除后核对合成内容及兄弟次序。
  如果所属文档仍有对被解除范围执行实例新增或删除的操作，无法等价保留时拒绝转换。
- `unpack_instance(docs, owner, instance, generation, unpack_mode::keep_nested)` 只解除外层。
  内层实例提升到所属文档，继续引用原资产。按 Base 到 Variant 的次序导入各层声明，重分配导入的操作 ID，
  同步调整依赖和回放次序，防止同一 ID 在不同来源层含义不同。
  来源层和放置点通过覆盖新增的内层实例仍由新增操作创建，提升时同步改写实例锚点和成员地址。
- `extract_prefab(docs, owner, root, asset_id, instance, generation)` 把本地根对象及子树提取到新模板，
  在原位置放回实例。调用方提供新的资产和实例 GUID。完整嵌套实例保留来源，只包含部分成员时拒绝提取。
  新模板内部保留对象和组件身份。指向外部的对象链接转为原文档的绑定操作，避免新模板依赖原场景。
  原有覆盖仍在原文档中重放。直接在提取范围内新增对象或实例的操作转入替换实例的覆盖，
  保持操作 ID、依赖和回放顺序。若新增操作的父对象或锚点无法在新作用域表达，拒绝提取。

解除和提取时，地址变化沿 Base、声明实例和新增实例操作向上层传播。Base 继承不添加路径，
同一模板的多个放置点分别加前缀。父地址、链接、覆盖目标、实例移动和锚点按各自作用域同步转换。
候选快照重新合成后，核对所属文档和受影响文档的对象数据、链接及实际兄弟顺序。
缺失来源、身份冲突、无法等价表达的操作或结果差异会使整个编辑失败。不会把普通 GUID、
资产引用或组件实例 ID 当成对象地址替换。编辑不写磁盘。

## 撤销与写回覆盖

`author_documents` 以资产 GUID 为键。调用方传入同一注册代下相关文档和完整来源链。
以下编辑入口都返回新的内存快照，调用方在成功后整体替换，保留原快照即可撤销此次编辑。
验证涵盖传入的文档，不扫描未提供的资产，也不执行磁盘提交。

- `revert_property(docs, owner, address, scope, generation)` 使用 `revert_scope::exact` 清除该路径的
  全部直接替换，`subtree` 同时清除后代替换。没有匹配项时返回 `missing`。若上级已整体替换，
  则拒绝撤销子级，诊断中给出上级操作 ID。结构操作须按 ID 撤销。
- `revert_overrides(docs, owner, entries, generation)` 按操作 ID 批量解除覆盖，清理对应回放顺序。
  若仍有集合外操作依赖它们，返回 `dependency` 并指出依赖者。撤销后重新合成，恢复当前模板的值。
- `apply_property_override(docs, owner, entry, destination, generation)` 将一条独立属性覆盖移到
  显式指定的当前实例来源或其 Base 链，也支持从 Variant 写回 Base。保留操作 ID，在目标文档末尾重放。
  同一实例 GUID 被删除并重新放置时，以最后一次创建的来源为准。旧实例的操作不能写回，
  也不能跨过中间层重新创建的对象、组件或实例写回更早的来源。
  跨入实例来源时移除对应路径前缀。目标必须可达，属性不能被中间层遮蔽，操作不能携带前置依赖或仍有依赖者。
  当前支持布尔、整数、浮点和字符串值。GUID、二进制、复合值、引用绑定和结构操作暂不支持写回。
  写回会影响共享该模板的其他实例，调用方应将受影响的文档一并提供给验证。

## 作者文档与 Schema 迁移

[作者文档接口](../../engine/include/gneiss/resource/scene/document.h)由编辑器或工具调用。作者格式 v2
使用独立的 Scene 和 Prefab 类型标识，保存本地对象、Base 引用、实例及其挂接、实例和文档各自的覆盖
及回放顺序。两类覆盖合计最多 65,536 条。读取 v1 时全部覆盖保留在文档层，保持原地址和顺序。
再次保存写入 v2，旧版工具无法读取。v2 绑定动作省略 `document` 时使用 local，
显式指定 document 时保存 `document: true`。不识别该字段或新增结构操作的旧工具会拒绝相应动作。
展开后的运行时资产格式不变。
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
