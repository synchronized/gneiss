<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 对象记录、引用与覆盖地址

[目标设计](README.md) · [场景、预制体与实例替换](scene-prefab.md) · [注册代与领域反射](reflection.md)

持久化地址与运行实体具有不同的有效期。用嵌套预制体的重导入检查引用重映射及覆盖冲突。

| ID | 契约 |
|---|---|
| REF01 | asset::ref&lt;T&gt; 仅 GUID，无 URI、Manager、版本或加载状态。 |
| REF02 | Asset Ref 接入 Caors 单 GUID Identity Reference，声明域和目标类型。 |
| REF03 | 反序列化不加载；扫描、依赖收集、异步加载和绑定分离。 |
| REF04 | Object Address 为 Instance Path + Object GUID。 |
| REF05 | Object/Component/Property Address 分离，组件实例 GUID 与 Property Name/Path 定位。 |
| REF06 | Prefab 内部相对引用，由声明上下文解析。 |
| REF07 | 首版支持同 Scene/Prefab 内引用，暂缓普通跨 Scene 持久引用。 |
| REF08 | 复合引用由 Gneiss 领域记录和扫描实现，不扩展 Caors 单 GUID 契约。 |
| REF09 | 先建立候选对象身份，再构造、解析引用、验证及激活。 |
| REF10 | 缺失或未解析引用保留原持久身份，不自动清空。 |
| REF11 | Runtime Handle 不保活 World，结合 World 生命周期与 Entity Generation 校验。 |
| ADDR01 | Scene 和 Prefab Instance 是 Identity Scope；普通 Hierarchy 不是。 |
| ADDR02 | Add Object Override 新对象归实例 Scope；普通 Reparent 不改变归属。 |
| ADDR03 | Variant 不增加 Scope，继承 GUID 不变。 |
| ADDR04 | 规范 Object Address 与上下文相关 Object Reference 分离。 |
| ADDR05 | Local/Document 引用基准由值的声明来源决定，合成时规范化。 |
| ADDR06 | 外层通过显式 Override 绑定，不支持 Parent Scope 跳转。 |
| ADDR07 | Scene Instance 身份独立于作者地址，同资产可重复加载。 |
| ADDR08 | 跨 Scope 身份转移显式产生 Address Remap，普通 Reparent 不迁移。 |
| ADDR09 | Duplicate 实例分配新外层实例 GUID，保留来源对象及内部实例身份。 |
| ADDR10 | Unpack/Extract 事务化迁移地址、引用和 Override Target，失败原文档不变。 |
| SP01 | Scene/Prefab 共享 Object Graph，资产语义独立。 |
| SP02 | Prefab Definition/Variant 为同一资产类型的两种内容。 |
| SP03 | Game Object 与 Prefab Instance 分表，Editor 统一视图，不强制额外 Entity。 |
| SP04 | 统一 Hierarchy Attachment：Parent Address + Sibling Order。 |
| SP05 | 文档级 Schema Manifest，每逻辑组件类型统一版本并关联完整 Description Schema。 |
| SP06 | 首版同类型组件唯一，保留 Component Instance GUID。 |
| SP07 | Authoring、Resolved、Cooked、Runtime 四种数据形态分离。 |
| SP08 | Resolved Graph 使用规范 Object Address，供 Preview/Cooker/Loader 共用。 |
| SP09 | Cooked 可使用紧凑索引，不替代作者身份。 |
| SP10 | Document Version、Schema Version、Format Version 与设计包版本独立。 |
| SP11 | 迁移同时处理 Value/Path，未解决覆盖保留诊断。 |
| SP12 | Editor 保留未知组件数据，Runtime/Cooker 默认严格验证。 |
| SP13 | Prepare/Build/Resolve/Validate/Commit 事务化实例化。 |
| PO01 | Property Patch 复用 Caors；Structural Operation 由 Gneiss 执行。 |
| PO02 | 每持久 Override Entry 单操作及稳定 ID，批次由 Transaction 组织。 |
| PO03 | 对象、组件、实例、可变序列元素使用稳定身份，不使用数组下标。 |
| PO04 | First/Last/Before/After 稳定 Anchor，缺失锚点产生 Conflict。 |
| PO05 | 领域 Patch Materialization 将持久意图转换为当前数据的 Caors Patch。 |
| PO06 | 普通 Rebase 在新 Base 重放原 Override，不要求三方 Merge 或 Diff 重建。 |
| PO07 | 显式迁移 Target/Path，保留 Override ID；不猜测名称。 |
| PO08 | 可选 authored_against 内容版本，仅诊断/变化检测，不锁定资产版本。 |
| PO09 | 扩展领域 Conflict，保留有序执行、明确依赖、独立操作继续。 |
| PO10 | Remove Object 删除当前合成子树，包括来源后续新增后代；须领域验证。 |
| PO11 | Apply Override 跨文档事务，显式目标来源层，验证引用作用域；首版优先属性。 |
| PO12 | Variant/Nested 分层递归合成，保留引用声明上下文。 |
| PO13 | Editor/Cooker/Scene Loader 共享纯逻辑 Resolver，不依赖 ECS。 |

## 地址与记录（名称 Accepted；API 草案）

```cpp
namespace gneiss::scene {
struct object_address { vector<guid> instance_path; guid object_id; };
struct component_address { object_address object; guid component_id; };
struct property_address { component_address component; caors::value_path path; };
enum class reference_origin { local, document };
struct object_reference { reference_origin origin; object_address address; };
struct component_record { guid instance_id; meta::stable_type_id type; caors::value data; };
struct hierarchy_attachment { optional<object_address> parent; uint32_t order; };
struct object_record { guid id; string name; bool enabled; hierarchy_attachment attachment; vector<component_record> components; };
struct prefab_instance_record { guid id; asset::ref<scene::prefab_asset> source; hierarchy_attachment attachment; override_set overrides; };
struct component_schema_entry { meta::stable_type_id component_type; guid description_schema; uint32_t schema_version; schema_fingerprint fingerprint; };
} // namespace gneiss::scene
// runtime_object_key 的归属待核验；不属于本次作者记录改名。
struct runtime_object_key { scene_instance_id scene; gneiss::scene::object_address address; };
```
地址 []/C 表示 Scene 普通对象，[X,Z]/M 表示嵌套实例对象。重命名、同 Scope 重排不改变身份；Variant 继承链不进入地址。Local 基准为声明所属 Scope，Document 为声明文档根（不是任意外部文档）；外层 Override 可绑定内层引用到外层对象。合成时规范化，原始来源数据不改写。Duplicate 仅重映射应随副本复制的引用，不盲目替换外部引用。Unpack 可保留嵌套实例或递归解除；分配无冲突身份并事务更新引用。运行时按 Scene Instance + Address 查找，World 身份与 Entity Generation 独立；临时对象无需持久索引。

Scene 多根、独立环境配置；Prefab 单根，Definition 持有 Graph，Variant 持有 Base Ref + Overrides。Document 级 Schema Manifest 定位历史完整 Schema 及依赖，同一 Document 每个 stable_type_id 仅一个 Schema Version/Fingerprint；跨 Document 合成前统一目标版本。复制、剪贴板及独立导出携带 Schema 上下文。未知 Schema 的 JSON 可能无法无损转为 Value，须保留不透明原始内容，具体编码待验证。迁移先读取 Header，按旧 Schema 解码需要的内容，执行领域/类型迁移及 Path 迁移，再验证、合成、构造。Resolved 记录含规范地址、Parent、Order、组件与可选独立 provenance；Cooked 默认展开、验证、裁剪编辑信息，拒绝未解决冲突。Prepare 后台纯逻辑处理；Game 安全点分配候选对象、建立索引、构造/绑定、验证；提交前 System 不可见，外部副作用延迟发布。新场景提交前失败时，默认非破坏性路径保留旧实例。提交后的故障依实际切换阶段处理，见[嵌套实例与场景切换](scene-prefab.md)。

## Override 执行草案

```cpp
struct override_entry { guid id; override_operation operation; };
// variant: property, add/remove/move_object, add/remove_component,
//          add/remove/move_prefab_instance
// property: component_address + stable logical operation
// placement: parent + first/last/before/after + optional stable anchor
```
混合排序 Anchor 区分 object_address 与 prefab_instance_address，避免依赖展开根 GUID。属性序列 Insert/Move 的持久锚点须转换为 Caors 当前执行位置（Move 移除后位置）；不可直接持久化位置下标。单操作先验证目标、依赖、Schema、领域约束，再原子执行；独立操作继续。状态 applied/already_satisfied/conflict/dependency_failed；新增 schema_mismatch/component_duplicate/hierarchy_cycle/scope_violation/root_constraint/invalid_reference/validation_failed 等诊断。新增身份碰撞后依赖不得误操作 Base 同 ID。Resolver 系统错误与普通冲突分离。

显式 Replace 同 Base 值仍保留；Revert 解除覆盖，Undo 恢复作者数据及 Override Set 而非仅 Resolved 值。保守归并须证明未来继承语义等价；祖先完整覆盖下子级 Revert 规则沿用 D08。Apply 显式指定 Base/Variant 层，引用不可合法迁移则拒绝；跨文档事务不等于已实现磁盘多文件原子提交。Variant 继承与 Nested 组合递归检测环及展开预算；新增 Nested 操作需准备来源。普通 Rebase 不依赖历史 Base 快照。

## 待验证项

具体 Caors Patch/Plan 签名、引用空值编码、复合引用扫描、Manifest 完整依赖定位、稳定锚点转换、跨 Scope 删除边界、Override 批次领域验证、未知数据无损保存及跨文档磁盘提交仍待验证。首版不扩大已确认的跨文档引用范围。
