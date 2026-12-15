<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 脚本绑定、调度与关闭

[目标设计](README.md) · [World、实体与组件存储](world.md) · [实体访问与结构事务](ecs-access.md) · [宿主、执行域与关闭](runtime-lifecycle.md)

从一次脚本调用挂起到恢复，核验 VM 所属执行域、对象身份及错误返回。模块换代和 World 退出都要处理未完成的调用。

## VM 与调度边界

GI38：每 Script World 一个 VM，Game 域串行访问；共享冻结 Registry，VM module/instance 独立。GI39–40：Lua Operation 桥接 CAORS Async Runtime；Completion 进入 Script Ready Queue，在安全点验证 World/Instance/Coroutine generation 后恢复，不直接重入 VM。GI41：正常返回 value，业务错误、取消、原生异常转换为 nil,error（异常附诊断）；不让 C++ 异常无控制跨 VM。GI42：Lua Reload 与 Native Registry 更新分离；候选编译验证后替换，默认重建实例，旧任务/订阅取消退休，发布前失败保留旧模块；Gameplay DLL 更新通过重启 Play Process。

### 轻量 Meta Bridge（覆盖 SC08–12、SC37 的旧 Binding Plan/DSL）

唯一原生类型描述来源为 CAORS Meta。Freeze 后每 VM 初始化一次：扫描显式 script::exposed 类型（也允许显式 bind），Pass 1 创建 Metatable，Pass 2 筛选 Property/Method/Constructor，验证参数、返回类型及权限，安装 Getter/Setter Table 和 C Closure。默认 explicit_only，可显式 all；成员 include/exclude，名称及只读限制；不因可达类型自动授权。未授权普通对象且无合法 Adapter 时报告绑定错误。VM 保活同一 Registry Generation；缓存 Meta Handle 和必要转换器，不复制描述图、不建 Binding Set/Node/递归 Plan/第二 Registry/通用 Plan Framework。

候选 API（未编译）：
```cpp
result<void, binding_error> bind_declared(lua_State*, meta::registry_ref);
result<void, binding_error> bind(lua_State*, meta::type);
```
Meta 注册一次，Script Metadata 与 Serialization Metadata 独立。Scalar/Enum/Sequence/Map/Optional 等通过已有 Capability 与统一 Lua 转换入口；普通对象 userdata，特殊 Entity/Asset/Async/数学运算使用 Adapter。Lua Table 完整数据构造/捕获及显式持久化可复用 Serialization Plan，须明确逻辑类型映射；普通属性/方法不经过 Serialization。首版不自动重载推导、隐式转换或复杂 Property Proxy。普通值拥有副本，嵌套修改显式写回；领域引用每次按稳定身份重定位，不长期保存 Value Ref/裸指针，不跨 yield 借用。原生转换入口在本次授权访问内优先借用，仅在不支持借用时回退到拥有型读取。借用结束前转成 Lua 自有值或可重新验证的领域代理。权限拒绝、目标失效及读取错误均不可通过复制绕过。高频路径允许 Typed Adapter、批量 API；无实测前不承诺性能。

### SC39–48 集中脚本调度

SC39 同一个启用脚本的 World 内共享一个 VM，不同 World 各自隔离；SC40 同 Module 共享函数/Prototype；SC41 实例独立状态；SC42 Lua 内部 Dispatcher；SC43 C++ 按 World/阶段进入 VM 而非逐实例调用；SC44 仅维护需要回调的活动实例；SC45 Event/Frame/Fixed/Interval，另可 Manual/Sleeping；SC46 Object Behaviour 与 Script System 共存；SC47 数据密集操作交 Native ECS/Jobs；SC48 默认 Meta Bridge，高频 Typed Adapter/Batch。Dispatcher 必须隔离单实例错误、延迟列表变更、遵守预算及结构提交；集中入口不消除 Lua→C++ 属性访问成本。Module/Function 共享不等于 Instance State 共享。Benchmark 1k/10k/100k 实例、GC、空回调、属性读写、Invoke、Vector、批量及 VM 初始化。

SC01–SC38：目标版本为 Lua 5.5。补丁版本、来源校验值及实际可用接口仍需核对。

### SC01–04 模块与 VM

独立可选 gneiss::scripting，C++ Gameplay 不依赖脚本。PUC Lua 5.5，替代 Luau/Lua 5.4 候选；不建多语言 backend 或通用 script_value。Script Context 共享冻结 Registry、编译设施；每个启用脚本的 Logic World 独立 Script World/VM、globals、module cache、instance。无每对象 VM。上层负责 World/领域绑定，核心不反向依赖完整 World。

### SC05–07 Asset 与组件

Script Asset 不可变，源码或目标字节码、模块/行为/参数 schema 与依赖；VM module/instance 非资产。每 Entity 单 script_component，内部 identified_sequence< script_behaviour_desc >，元素 GUID 区别于行为定义 GUID。配置持久化，VM 栈、临时变量、协程和运行时 handle 不保存；Save Game 显式 schema。
```cpp
struct script_behaviour_desc {
 asset::ref<asset::script> source;
 guid behaviour;
 value parameters;
 bool enabled = true;
};
struct script_component { identified_sequence<script_behaviour_desc> behaviours; };
```
Runtime component 保存非拥有 instance handle，由 Script World 管理，按元素身份关联而非数组位置。

### SC08–12 Binding 与原生对象

显式授权 Binding + Meta 辅助生成，冻结 Registry 上安装轻量 Meta Bridge（见 GR04）；不自动开放全部反射，不新增强制 Capability。类型化 thunk，避免每次查找。普通值拥有副本；领域对象保存 scope+handle/generation，每次解析；GC 不销毁 Entity；领域 Adapter 按 World/Entity 身份和授权 Context 访问，不恢复 C++ game_object Facade。按类型发起的新查询读取当前组件。绑定既有实例的 proxy 还须验证 World、实体代和组件实例身份，不能在同类型组件删除重建后自动转向新实例，不长期保存 EnTT 地址；遵守 Physics Authority。VM 保活 Reflection Generation，覆盖 Registry、绑定及代码寿命。

### SC13–15 生命周期与 ECS

内部构造恢复参数；普通用户 on_create/on_start 在事务提交后执行，on_update/on_fixed_update/on_destroy 遵循领域安全点及关闭契约；普通回调不可挂起。候选阶段不执行不可补偿用户回调。统一 Script System，Game Executor 串行、保守独占访问，结构修改复用 ECS/World Command Buffer，非结构写遵守领域契约。错误不自动回滚已提交操作。

### SC16–17 异步与事件

显式 task.spawn / task.await，桥接已有 Async Runtime，不建 IO/Timer/Worker Pool。完成投递 Game 安全阶段，校验 World/Instance/Coroutine generation，不直接在 Worker 恢复 VM，不重入。事件由领域安全点派发，实例拥有订阅，销毁解除。无全局 Event Bus。

### SC18–20 Schema 与热重载

参数定义 GUID/name/type/default Core Value，重命名保留，删除或不兼容保留失效数据并诊断。Script Schema 独立于冻结 Native Meta Registry；专用 Inspector，Core Value 持久化。候选编译/验证依赖及 schema→准备实例→安全点发布→退休旧任务/订阅/对象；默认重建实例，兼容 authoring 参数及显式迁移状态保留，临时变量重置，旧协程取消。发布前失败保留旧模块；发布后回调失败按实例故障处理，不自动恢复旧模块。Preview 可自动，Play 显式。候选初始化不得隐式产生不可回滚的外部副作用；完整事务不承诺。

### SC21–25 预算、隔离、目录与路线

VM allocator 接 Tagged Memory；GC 原生；错误隔离到实例，编译失败保留旧版，初始化/Update 失败禁用并诊断；无效 handle/类型错误拒绝。受控宿主 API，不开放系统命令、任意指针、动态库、默认网络；不承诺隔离恶意 Mod。目录 scripting/{binding,behaviour,module,async,asset,libraries,diagnostics,debug,detail/lua}。单 Runtime Target，构建工具可独立。

### SC26–27 Lua 构建与库

固定官方源码，CMake；不强制第三方 C++ binding，不提供 LuaJIT/Luau/5.4 兼容。Lua 头及 state 不进入普通 Gameplay API。选择性开放 base/table/string/math/utf8，coroutine 受控；io/os/package/debug 不默认完整开放，load/loadfile/dofile 禁用，math.random 改用 Gneiss RNG。gneiss.io/assets/task/time/random/world 为现有设施 binding。Lua 5.5 具体 C API 以锁定源码为准。

### SC28–29 Operation 与 Scope

Lua Operation 为已提交单消费者操作，非 C++ lazy task；重复 await 拒绝，when_all 消费多个 operation 并遵守结构化取消/排空。Instance/Script World/World scope 层次为逻辑所有权，具体实现复用 Async；等待状态独立保活，不借用 C++ 栈。等待者结果就绪后只允许在 Script Ready 安全点恢复，销毁停止 admission、取消等待、禁止旧业务恢复、关闭 coroutine。Operation 丢弃不等于强制销毁已启动 C++ task；由 scope 排空。
```lua
local task = require("gneiss.task")
local io = require("gneiss.io")
task.spawn(function()
    local buffer, err = task.await(io.read_all_async("data://config.json"))
    if buffer then buffer:close() end
end)
```
### SC30 错误与 Yield

Protected Call；统一 thunk，C longjmp 不跨非平凡 C++ RAII，可能分配的 Lua API 也需审查。优先验证 C++ 编译模式，不吞 VM 内部异常，不让业务异常无控制穿越 VM，不跨不可 yield 边界。Allocator 不抛异常，realloc 失败保留旧块。具体 lua_resume/yield/close API 与异常配置 P0 验证。

### SC31–32 Userdata / Buffer

vec/quat/guid 拥有值；Entity/Body 等使用带所属域的非拥有 handle；asset ref GUID、handle 驻留需求、snapshot 固定版本；shared_byte_buffer 不可变共享。拥有型 userdata 的 close/__close/__gc 幂等，GC 兜底。Buffer size/slice(offset,size)/to_string/close，零基字节偏移，slice 保活 backing，to_string 首版复制。External String/Fixed Binary Chunk 后续验证，若启用必须保活底层字节直到 VM 最后引用结束，不能仅依赖 module cache 条目。

### SC33–34 Module Resolver / Asset

逻辑 module name→registry→asset GUID→snapshot→VM module；异步预加载、同步 require，无隐式 IO。静态扫描仅辅助，动态依赖显式声明；未准备报错，动态 load_module_async，首版拒绝循环初始化。每 World cache。Cooked 记录 runtime family/version/profile、bytecode compatibility、module identity、dependencies、behaviour/property schema、executable chunk。Release 可信 cooker 字节码，开发受控源码；不承诺跨架构/版本字节码兼容。具体 ABI 待冻结。

### SC35–36 GC 与执行预算

VM heap、外部资源、Asset Buffer、绑定缓存、Operation 分开统计；GC step 软预算非硬实时。Instruction hook 软指令预算，限制 callback、active task、pending operation、event queue；不能中断任意 C++ binding，不能视为恶意代码 sandbox。VM hash seed 与 Gameplay RNG 分离。

### SC37 Binding API（GR04 修订）

使用 Meta Metadata 与 bind_declared/bind，不再使用独立 DSL。
内部 converter/userdata_traits/function_binding；整数范围检查，超范围 uint64 不隐式转 float，float 有限性/领域约束按契约，GUID 非数字，nil 明确可空，Table 不自动转任意对象，借用不跨 yield。可生成 LuaLS stub。

### SC38 关闭

停止普通接纳并撤销旧业务恢复资格。由外部协调器在合法安全点交错推进取消、退订、协程关闭、资源移交与异步清理。仍能进入 VM 的调用与清理完全结束后关闭 VM，随后按最后依赖释放绑定缓存、代码凭证与 allocator。关闭回调不得启动新任务。不能要求旧协程重新进入业务逻辑才能完成排空。见下文「Lua 调度、访问与关闭」。

## Lua 调度、访问与关闭

本节把 GI38–42、SC01–48 与 [AS / WRE](runtime-lifecycle.md)、[组件更新](component-lifecycle.md) 对齐。沿用 PUC Lua 5.5 的设计选择。补丁版本、编译方式、具体 C API 及 Web 可行性仍由 P0 核验。

### 一次脚本调用的所有权

| 对象 | 谁管理 | 何时失效 |
|---|---|---|
| Script Context | 宿主组装编译设施和冻结的反射代 | 最后一个 VM、转换器及其清理不再借用相关数据或代码后 |
| Script World | 所属 World 的脚本集成管理 VM、模块缓存、调度列表 | 该 World 关闭，其他 World 的同名模块不受影响 |
| 行为实例 | Script World 按实体、组件实例和行为元素身份关联 | 行为移除、组件重建或实例被替换。持久 GUID 不授予旧运行时身份 |
| 挂起等待 | 所属任务持有等待记录，外部操作由对应领域保活 | 本次等待已结算且必要访问结束。协程可继续发起下一次独立等待 |
| 原生资源 | 由各领域按实际需求、借用和在途工作管理 | Lua 失去最后引用不一定意味着底层工作已完成 |

**例子**　同一实体挂载两次相同行为定义，元素分别是 A 和 B。两者可共用模块函数，但参数、订阅和任务属于各自实例。调换顺序不交换状态。删除 A 再 Undo，即使作者 GUID 恢复，旧 A 的 IO 回调也不能写入新 A。B 继续运行。显式共享的模块级可变状态要单独审查，不能用它代替实例字段。

### Meta Bridge 的访问检查

1. 固定同一反射代，第一阶段准备类型表，第二阶段验证成员、参数、返回类型和转换器。候选安装失败时不能将半安装入口交给用户脚本。首版可用尚未发布的 VM 做初始化隔离，失败时清理候选；这不要求每次脚本热重载都重建 VM。
2. 分别验证类型是否允许暴露、成员能否调用、当前访问域能否读写，以及实际目标是否仍有效。只读成员返回嵌套对象时，不能通过子对象代理绕过只读限制。普通值修改须显式提交；领域状态仍走相应验证。
3. 区分“重新查询实体当前的组件”和“继续操作原来的组件实例”。前者可取得重建后的新对象，后者必须拒绝过期实例。跨挂起仅保留拥有数据或可验证身份。恢复后重新申请权限，需要写回旧计算结果时再核对请求代与所依赖的描述版本。
4. 在受保护的入口测试数值越界、空值、类型不匹配、只读写入、原生异常与分配失败。不能在 Lua 仍可能非局部退出的路径上遗留未经保护的 C++ 析构责任。业务错误按 GI41 交付，VM 无法继续执行或无法构造错误对象时走宿主故障路径，不承诺所有失败都能分配错误字符串。

### 等待者终态与恢复资格

普通生命周期回调、UI 分发和同步原生访问不能挂起。需要异步工作的行为显式创建任务，普通回调返回。相同意图仍在途时，不因下一帧再创建一份任务。任务消费单个 Operation 一次，底层仍可由 AssetManager 在多个等待者之间合并工作。

| 竞争点 | 处理 |
|---|---|
| 调用在登记等待前已经完成 | 登记时观察已有结果，或由同一同步边界安排交付。不得丢失唤醒，也不得从完成回调递归进入 VM。 |
| 完成与取消相遇 | 取消请求只表达意图。最终只有一个等待结果获胜。实例仍有效时，取消终态可以按约定返回给任务。 |
| 完成已入队，随后实例被销毁 | 消费记录并释放结果。撤销的是继续执行业务的资格，不能再发第二个取消终态。 |
| 同一协程从等待 A 转到等待 B | 核对当前等待对应的操作。A 的迟到通知不能再次恢复协程、唤醒 B 或清除 B 的记录。可用等待记录身份，不强制新增公共编号。 |
| Ready 队列已满 | 未接纳工作明确拒绝。对已接纳等待，保留可达的完成与清理路径。候选方案为预留交付容量，或在等待记录中保留就绪状态供 Owner 核对。不得阻塞等待 Game 自己腾出空间。 |
| 外部工作仍在使用 Buffer | 即使不再恢复 Lua，原生 Owner 仍跟踪实际使用。只在访问结束或合法移交后解除保活。 |

外部完成端只接触独立存活的记录与拥有型数据。Game 安全点按所属 World、VM、行为实例、协程和当前等待逐层核对，再决定是否恢复。不得由 Worker、IO、音频或平台回调直接调用 Lua。关闭时清理通道不依赖下一次正常 Update，也不强制恢复已失效的业务代码。

### Dispatcher、换版与停止

- **派发期间修改列表。** 固定本批次的迭代范围。已移除实例先逻辑失效，到达其位置时重新检查。新增行为在适用的后续边界纳入，不递归执行整批。一个实例的普通业务错误按策略禁用并诊断，其他合法实例可继续。VM 级故障另行处理。
- **发布之前。** 在隔离候选中核对依赖、Schema、行为身份和可迁移参数。同步 require 不发起 IO。未预载模块、循环初始化或候选失败时，保持当前模块、实例和订阅。不得让候选提前注册可触发的正式业务回调。
- **发布边界。** 等当前受影响的调用退出后，在安全点切换已验证的模块及实例关联。旧订阅立即失去业务资格，后续注销仅处理原身份。旧等待结果即使已排队也不能转给新实例。发布后 on_start 失败按新实例错误处理，不把已发生的业务副作用描述成已回滚。Lua 模块换版不替换 Native Registry，Native Gameplay 更新按独立 Play 进程策略处理。
- **关闭。** 先关闭普通入口，解除订阅及回调访问，再按依赖交错推进协程关闭、等待记录结算与外部清理。例如资源由挂起任务持有、外部清理需要该任务放弃租约时，先在安全点完成必要关闭，不能先等待所有外部工作消失。关闭处理器只执行允许的清理，不启动新业务。若外部记录已独立保活且绝无进入 VM 的路径，可由原生 Owner 继续排空。仍依赖 VM 的部分必须在 VM 销毁前处理。allocator、绑定缓存及代码凭证须覆盖最后一次关闭与析构。

### Web 和执行预算

Web 按宿主回调分批处理就绪任务和 Dispatcher 工作。跨轮保留明确进度，避免当前项反复执行或尾部实例长期得不到调度。不能把同步原生调用或普通回调任意切成可挂起操作。分别测量最长一次绑定、整批派发、GC、错误路径及退出回调。指令预算不能证明一次原生调用有时间上限。若某项耗时过长，先评估减少输入量、显式分批或改成拥有输入数据的异步操作。

按 VM 堆、共享 Buffer 实际分配、绑定缓存和待完成操作分开统计。Slice 与原 Buffer 共享 Backing 时不重复计算。对显式 close、协程关闭和 GC 先后到达的情形，验证每份所有权只释放一次。
