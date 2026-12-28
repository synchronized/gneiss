<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 组件目录、安装与写回

[目标设计](README.md) · [注册代与领域反射](reflection.md) · [实体访问与结构事务](ecs-access.md)

用带资源引用的组件检验构造、移动、替换和销毁。异步结果返回时必须重新确认目标实例，防止写入同槽位的新组件。

## Component Capability CC01–CC18（已确认）

- CC01 Traits 描述 Component/Description 类型关系；Adapter 提供领域行为，显式注册与 Traits 冲突拒绝。
- CC02 role(authoring/runtime/derived/internal) 与 storage(value/tag) 正交；持久化显式授权。
- CC03 Component Type GUID、Description Schema GUID、Component Instance GUID 分离。
- CC04 Capability 按需提供 contains/install/remove/borrow、validate/capture/update、依赖与生命周期操作；不强制空回调。
- CC05 Validation/Install/Update/Reference/Activation Context 分权，验证不启动 IO 或领域副作用。
- CC06 普通构造后 emplace 或受控原位安装；不可移动类型需验证 EnTT 存储策略，不假定 Plan 拥有值可直接转移。
- CC07 Plan 转换 Data Value 与 Description，Adapter 更新 Runtime Component，保留非作者运行状态。
- CC08 Update Guarantee 分 strong/basic/unsupported；批量原子操作不得依赖 basic 更新。
- CC09 Authoring/Inspection/Save Game Capture 分用途及 Schema；首版作者采集，保留逻辑引用而非运行句柄。
- CC10 先分配全部对象及安装组件，再绑定引用、验证、激活；失效逻辑身份保留。
- CC11 Caors Identity Reference Scan 发现 GUID，Gneiss 处理复合引用及 Required/Optional/Reference、Live/Pinned 策略；特殊依赖显式补充。
- CC12 可选 prepare/activate/deactivate；普通数据组件不强制生命周期；准备失败不发布，激活失败需隔离或补偿。
- CC13 Install 与 Activate 分离；Installed/Bound/Prepared/Active/Deactivating/Removed 为逻辑状态，不强制每组件枚举。
- CC14 默认 Capture → Patch → Validate → Update；直接 Meta 写入须显式授权，不绕过领域约束。
- CC15 默认 Adapter 按可用能力生成；C++ Traits 只证明可编译，不证明深复制或强事务语义。
- CC16 Borrow 限于合法同步访问范围，不默认跨 await、结构提交、World 或注册代；长期定位重新解析地址。
- CC17 World 权威管理身份、索引、事务、安全点和发布；Capability 不自行提交。
- CC18 普通 ECS 类型不强制反射；仅动态操作、持久化、编辑等按需注册。

相关约束见本页 CC01–18、[实例提交](scene-records.md)和[注册代](caors-integration.md)。注册、Adapter、CL01–24 与 CUD01–36 已确认；具体算法及实际保证待验证。RC 编号在本文件作用域内使用。

| ID | 已确认契约 |
|---|---|
| RC01 | Registration Context 仅注册阶段有效。 |
| RC02 | 不建立独立 Component Registry。 |
| RC03 | Adapter 为类型级 Capability。 |
| RC04 | 默认 Description 等于 Component。 |
| RC05 | 允许独立 Description。 |
| RC06 | 模板生成类型擦除 Adapter 函数表。 |
| RC07 | 支持默认与自定义 Traits。 |
| RC08 | 不可移动组件直接在 ECS Storage 构造，存储策略需验证。 |
| RC09 | Adapter 不捕获具体 World 或运行服务。 |
| RC10 | Operation Context 传入执行环境。 |
| RC11 | 自动收集持久化 Description Root。 |
| RC12 | 冻结后统一编译 Plan。 |
| RC13 | Catalog 是不可变派生索引。 |
| RC14 | 支持显式纯运行时组件。 |
| RC15 | 默认 Adapter 不假设全部构造/赋值能力。 |

## 类型关系与注册

```cpp
register_component<transform>(ctx);
register_component<mesh_renderer, mesh_renderer_description>(ctx);
register_component<rigid_body, rigid_body_description>(ctx);
```

默认 Description=C；复杂组件使用临时类型化 Description，持久记录仍是 caors::value。作者 mesh_renderer_description 持有 asset::ref，运行 mesh_renderer 持有 asset::handle。不可移动 rigid_body 原位构造，不通过 any 移动。沿用 CC01 的 Traits 类型关系与显式注册冲突拒绝；CC02 的 role/storage 正交、持久化显式授权；CC03 的三类 GUID 分离；CC18 普通 ECS 类型无需注册。

## Adapter 实施方向

模板 Traits 生成不可变函数表，运行时按类型查询，不为每 Entity 分配 Adapter。概念签名如下，最终参数和擦除类型待源码审计：

```cpp
struct component_adapter {
    type_id component_type;
    type_id description_type;
    result<void> (*validate)(component_validate_context&, meta::any_ref);
    result<void> (*install)(component_install_context&, meta::any_ref);
    result<void> (*update)(component_update_context&, meta::any_ref);
    result<void> (*capture)(component_capture_context&, meta::value_ref);
    result<void> (*remove)(component_remove_context&);
    // contains, borrow, dependencies, resolve_references
    // optional prepare, activate, deactivate (CC04/CC12)
};
```

按 CC04 按需提供操作，不强制空回调。validate 不启动 IO 或副作用；输入借用须只读，capture 输出与访问权限按实际 Caors API 确定。默认 Traits 按类型能力生成；可编译不证明深复制或强事务保证（CC15）。自定义 Traits 可实现 validate/install/update/capture/remove 等；注册入口统一。Context 按 CC05 分权，不授予任意 World 修改或自行提交权限。具体受限 Context 字段尚未冻结。

## Catalog 与注册流程

注册确认 C/D 类型关系，生成 Adapter，注册 Capability，收集已授权 Description Root，记录领域注册请求。冻结后编译 Plan、导出 Schema、建立并验证 Catalog。Catalog entry 关联 Component Type GUID、Native Type ID、Description Type、Adapter 借用、Plan/Schema view；不独立拥有或修改 Capability。按 GUID 和 Native Type ID 查询，后者不持久化。整代保活见 [Reflection Generation](reflection.md)。

## 后续已确认：CL01–12

CL01 World State 负责事务边界和发布；CL02 Adapter 不自行提交；CL03 Install/Activate 分离；CL04 普通组件不强制领域生命周期操作；CL05 Scene/Prefab 新建候选事务；CL06 独占结构阶段隔离；CL07 不依赖 Pending Tag 过滤；CL08 异步依赖提前准备；CL09 独占阶段禁止挂起；CL10 不跨帧独占；CL11 记录已完成阶段并逆序清理；CL12 新建与现有更新分别定义保证。具体执行及 Entity Access 见 [ECS Access & Transaction](ecs-access.md)，以该文的 Structural Phase + Transaction 分离为准。Adapter 中途失败的局部清理、Journal 登记失败及外部激活补偿仍需细化。

## 组件更新（CL13–24）

Strong 覆盖领域可观察状态；Basic 失败仍有效但可能改变；Unsupported 拒绝。不得默认 Remove+Install。值语义组件可生成默认更新；原子批次采用可失败 Prepare Update + 无失败 Commit Update，候选 RAII 类型擦除；异步依赖准备与同步准备分离，提交前重新验证目标。Basic 不参与原子批次，不隐式降级；首版不强制通用 Rollback Update。具体签名及领域保证待验证。

## CUD01–CUD36

| ID | 契约 |
|---|---|
| CUD01 | Update、Replace、Install、Remove 语义分离 |
| CUD02 | 不默认通过 Remove + Install 实现 Update |
| CUD03 | 保留 Strong、Basic、Unsupported 更新保证 |
| CUD04 | Strong 覆盖事务范围内的领域可观察状态 |
| CUD05 | 更新保证可以根据具体更新操作确定 |
| CUD06 | 普通值语义组件支持默认 Prepared Update |
| CUD07 | 异步依赖准备与同步 Prepare Update 分离 |
| CUD08 | 可失败 Prepare 与无失败 Commit 分离 |
| CUD09 | Prepared Update 使用拥有型 Move-only RAII 状态 |
| CUD10 | Commit 无失败保证不等于单纯 noexcept |
| CUD11 | Basic Update 不进入原子批次，不静默降级 |
| CUD12 | 首版不强制通用 Rollback Update |
| CUD13 | Authoring Configuration 与 Runtime State 分离 |
| CUD14 | Runtime State 默认按领域规则保留 |
| CUD15 | Meta Update 不决定领域状态保留策略 |
| CUD16 | 异步更新提交前按操作语义验证必要的 World/Entity/Component 身份、Description Revision、Request Generation；不新增通用 Validation Token；拒绝过期写回不等于取消共享 Producer |
| CUD17 | Entity Generation 与 Component Incarnation 分离 |
| CUD18 | Description Revision 与普通 Runtime State 变化分离 |
| CUD19 | 过期 Update 不得覆盖当前配置 |
| CUD20 | 原子批次采用 Prepare All → Validate → Commit All |
| CUD21 | 单项 Strong Guarantee 不自动证明批次原子性 |
| CUD22 | Commit-required Activation 与 Deferred Activation 分离 |
| CUD23 | 不强制所有 Component 具有统一 Activation State |
| CUD24 | World Structural Phase 不自动授予领域服务独占权限 |
| CUD25 | 领域副作用必须满足承诺范围内的隔离或可靠回滚契约；补偿不等于回滚。跨领域采用局部事务，派生更新失败不默认撤销权威提交；必要副作用仍须满足事务保证。不可逆提交异常失败须报告实际已提交事实及不变量状态，必要时 Faulted，不伪装成未修改的普通失败。不建立全局 Transaction Result 或 Coordinator Framework。验收覆盖候选丢弃、回滚、补偿、过期结果及提交后故障 |
| CUD26 | 不支持领域隔离的操作不得参与对应原子事务 |
| CUD27 | 普通用户回调默认发生在事务提交之后 |
| CUD28 | Post-commit Failure 不隐式回滚已提交事务 |
| CUD29 | Authoring Transaction 与 Preview Transaction 分离 |
| CUD30 | Preview 失败不必撤销合法 Authoring 修改 |
| CUD31 | Undo / Redo 以 Authoring Document 为主要操作对象 |
| CUD32 | 不支持增量更新时允许重建 Preview Instance |
| CUD33 | Scene Replacement 首版采用明确的多阶段操作 |
| CUD34 | 不宣称任意 Scene Replacement 具有全局原子性 |
| CUD35 | Adapter 生命周期操作按需提供 |
| CUD36 | 不建立独立 Component Update Transaction Framework |

## 实施细化

异步阶段仅拥有输入和依赖候选，不借用 ECS；同步 Prepare 根据提交时当前状态构建候选，验证 World/Entity/Component incarnation、Description revision、request generation。普通运行状态变化不增加描述 revision。修改描述不改变 component incarnation；删除重建产生新 incarnation，Undo 恢复作者 GUID 不复活旧运行时身份。Strong 包含领域可观察状态；Basic 保持有效但允许部分改变。注册描述能力，具体 Plan 决定保证。候选 Move-only RAII，销毁遵循领域执行域。批次先全部准备、验证跨组件约束及领域隔离，再无失败提交；不以 noexcept 或单项 Strong 推断批次保证。普通回调及事件提交后交付，失败按领域/World 策略处理，不隐式回滚已提交事实。普通数据组件保留授权直接写入；受约束组件走领域验证，外部绑定采用 Prepared Update；Caors Meta Setter 不承担领域事务。不能虚构第三方无失败保证，若既无法隔离又无法在可观察前可靠回滚，则拒绝进入强原子批次。事后补偿不得用作原子性证明；旧绑定按实际保活及退休条件释放。

```cpp
// 概念签名，实际 Caors API 待验证
struct component_update_ops {
    result<void> (*update)(component_update_context&, meta::any_ref);
    result<prepared_component_update> (*prepare_update)(component_update_context&, meta::any_ref, prepared_dependencies&);
    void (*commit_update)(component_commit_context&, prepared_component_update&&) noexcept;
};
```

默认值语义更新须验证无失败切换、无外部副作用及状态保留，不能仅凭 nothrow swap。Health 的绝对值/比例/损失量保留由领域决定。Physics 可使用 detached candidate、Render 使用 unpublished resource；World 独占不代表服务独占。必要激活在提交前准备并无失败切换，延迟激活失败不撤销提交。Editor 作者数据与 Preview 分别提交；Preview 可保留旧绑定或重建。Scene Replacement 先准备新场景、提交、退休旧场景，默认不承诺全局原子切换。

## 验证门禁

已有验证范围见[重构检查](../engineering/checklists/reconstruction.md)。Jolt/Granit 隔离和无失败切换、跨领域批次仍需独立验收。历史待讨论段落保留为验证背景；CL13–24 与 CUD 已确认设计，不代表实现完成。

GWE01–16 已确认；遵循 World Design 的身份、借用及结构边界。

## 组件写回与更新保证

CUD16–19 的校验取决于具体操作。以下例子只讨论基于描述准备、只允许当前请求更新绑定的操作。各项可由现有领域身份组合表达，无需为每个普通组件增加五个字段。

| 在异步准备期间发生的变化 | 返回时的判定 |
|---|---|
| World 销毁后在同一地址新建 | 原 Endpoint 保持关闭，不能重新定位到新 World。 |
| 实体槽位复用 | 核对所属 World 及实体代，旧 ID 无效。 |
| 同一实体移除再添加同型组件 | 即使内容完全相同，实例身份已经改变。旧请求只能清理自己的结果。 |
| 组件仍在，描述 A → B → A | 内容相等不能恢复旧描述版本。验证准备所依赖的版本。 |
| 描述不变，旧尝试被新请求替代 | 旧成功、错误或取消都不能改写新请求的结果、诊断或等待状态。 |
| 仅运行态变化 | 不因此递增描述版本。按领域策略从提交时状态保留或重新计算运行值，另行核对操作真正依赖的状态。 |

**示例**　新绑定准备期间 Health 从 80 变为 65。若该操作约定保留绝对生命值且新上限允许，最终应保留 65。不能把准备时捕获的 80 写回。若批次另一项准备失败，旧绑定和 65 都保留。若某项只有 Basic 保证，应在原子执行前拒绝该组合。

身份检查要覆盖最终应用与匹配请求的收尾。后台回调无权直接改组件。已过期的结果释放自己持有的候选与租约，不能按实体和类型无条件清除当前请求。校验与实际切换之间不得重新开放冲突修改。外部服务若可能并发改变，按其自己的隔离契约再次检查或预留，World 独占不足以证明安全。
