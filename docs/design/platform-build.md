<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 平台、构建与安装消费

[目标设计](README.md) · [Caors 消费边界](caors-integration.md) · [Granit 消费与交接](granit-integration.md)

从空的外部工程验证安装消费。Headless 配置应能在缺少窗口、图形 SDK 和编辑器依赖时启动并退出。共享条目只约束 Gneiss 的消费和交接。

## 构建契约

BA-D01=A、BA-D02=A、BA-D03=A。

| ID | 现行规则 |
|---|---|
| BA01 | Layer/Module/CMake Target/物理 Library 独立概念。 |
| BA02 | 完整 engine assembly，物理库按 GRL 及依赖验收确定。 |
| BA03 | Resource Data 可独立编译复用，候选 gneiss::resource_data；不要求独立发布动态库。 |
| BA04 | 独立正式公共 namespace gneiss::asset::tools，Runtime 不链接开发期 Import/Cook 依赖。 |
| BA05 | 复杂模块可用内部 Object Library；检查 include 边界、usage requirements、PIC、导出宏与最终链接依赖。 |
| BA06 | 编译期 Feature 裁剪。 |
| BA07 | 官方 Build Profile；配置阶段拒绝非法依赖组合。 |
| BA08 | 编译期 Feature 与运行时启用配置分离；避免公共类型布局随宏任意改变。 |
| BA09 | Gameplay 与 Host 使用匹配版本、工具链、C++ ABI、运行库和 Feature 配置。 |
| BA10 | 版本化模块入口；extern C 入口不意味着后续 C++ 接口具有稳定 C ABI。 |
| BA11 | 同进程不得重复 CAORS/Gneiss Runtime 状态、类型身份、TLS、StringName Pool；显式注册并统一 Freeze。 |
| BA12 | Web Gameplay 静态链接，复用逻辑注册入口。 |
| BA13 | 首版不支持任意 Native DLL 热卸载，修改 Native Gameplay 重启 Play Process。 |
| BA14 | 不承诺跨版本稳定 Plugin ABI。 |
| BA15 | Editor、Cooker、Schema Export 独立构建。 |

Target 与 executable 名称以 Repository Layout 候选矩阵为准；内部共享编译单元按实际依赖确定。Scene Resource / Resolver 与离线算法按需作为内部可复用编译单元，不迫使 Cooker 链接完整 Runtime。Resource Data 在同一进程中的链接与符号所有权须验证，不能因 Runtime/Pipeline 同时使用而复制全局状态。Native Gameplay DLL 模式 Host 与 DLL 共享 Runtime/CAORS；Native Release 可 static/shared，Server/Cooker static 优先，Web static，Editor shared 优先。C ABI 入口候选 gneiss_get_gameplay_module(host_api_version)，实际握手及 ABI 指纹待 GM00/GM01 验证。

候选 Feature：GNEISS_ENABLE_RENDER/PHYSICS/ANIMATION/AUDIO/INPUT/UI/TEXT/SCRIPTING，GNEISS_BUILD_EDITOR/TOOLS。关闭 Physics 时不编译依赖其查询的动画节点/组合功能，Animation Core 仍可用；完整 UI 显示依赖 Render/Text，逻辑 UI 可独立评估。运行时不得启用未编译能力。

| 默认 Profile | 基础/资源数据 | Asset/World | Render | Physics/Animation | Audio/Input/UI/Text | Lua | Pipeline/Editor UI |
|---|---|---|---|---|---|---|---|
| Client | 是 | 是 | 是 | 是 | 是 | 是 | 否/否 |
| Dedicated Server | 是 | 是 | 否 | 是 | 否 | 是 | 否/否 |
| Web Client | 是 | 是 | 是 | 是 | 是 | 是 | 否/否 |
| Editor | 是 | 是 | 是 | 是 | 是 | 是 | 是/是 |
| Cooker | 是 | 否 | 否 | 按需离线算法 | 否 | 否 | 是/否 |

默认矩阵不是全部合法组合，也不代表第三方 Web 能力已验收。Server 可保留权威 Root Motion/骨骼碰撞。Headless 不初始化 GPU/Audio Device。

## F01.1 第三方归属（DEP01–12，Accepted）

| ID | 契约 |
|---|---|
| DEP01 | 依赖由实际使用模块负责。 |
| DEP02 | 最终组合工程协调共同依赖版本。 |
| DEP03 | Caors 不引入游戏或图形领域依赖。 |
| DEP04 | GLM 统一版本及 ABI 配置。 |
| DEP05 | Gneiss Platform 拥有 SDL3 Window。 |
| DEP06 | Granit SDL3 Surface Integration 可选，借用窗口。 |
| DEP07 | ImGui GPU Adapter 与应用 Context、输入及生命周期分离。 |
| DEP08 | Importer/Cooker 依赖不默认进入 Runtime。 |
| DEP09 | GPU Backend 不传播至 Headless。 |
| DEP10 | Tests、Benchmarks、Host Tools 不成为 Runtime 必需依赖。 |
| DEP11 | 复用前核验版本、配置及许可证。 |
| DEP12 | 选型、Target 可见性、物理链接分别决定。 |

归属：Caors Math/GLM、开发期 Catch2/ctrack；Granit GPU Backend、Shader Tools、可选 SDL3/ImGui Adapter；Gneiss World/EnTT、Platform/SDL3、Physics/Jolt、Editor/ImGui、Asset Importer/Cooker。具体 GPU backend、VMA、音频、Profiler、压缩及解析器选型与版本仍为候选；运行时只保留实际所需格式能力。Caors 当前 catalog 声明 GLM 1.0.3、Catch2 3.15.0、ctrack 1.1.0（固定审计 SHA 99db6521cfff3004f43a301811e7e816f4dafc9e），不等于新版本冻结或许可证原件验收。

## F01.7 CMake 基础设施（CMB01–18 Accepted；实施 Planned）

| ID | 契约 |
|---|---|
| CMB01 | Caors 提供公共 CMake 基础设施。 |
| CMB02 | 构建模块独立于 C++ Runtime 消费。 |
| CMB03 | 公共机制与项目策略分离。 |
| CMB04 | 统一 Warning、Werror 实现。 |
| CMB05 | 编译选项优先 Target 级。 |
| CMB06 | 不向第三方及消费者传播私有 Warning。 |
| CMB07 | 统一 Platform / Compiler / ABI 探测。 |
| CMB08 | Host 与 Target 探测分离。 |
| CMB09 | 统一 Sanitizer 配置机制。 |
| CMB10 | 统一 Static / Shared 解析机制，遵守 CPB27/50。 |
| CMB11 | 统一依赖解析及缓存机制。 |
| CMB12 | 各项目独立维护依赖 Catalog。 |
| CMB13 | 支持 Source Tree 与 Install Tree 消费。 |
| CMB14 | 根 CMakeLists 负责整体编排。 |
| CMB15 | 保留原生 CMake Target API。 |
| CMB16 | 不建立大型自动化构建框架。 |
| CMB17 | 公共构建模块具有独立版本兼容及测试契约。 |
| CMB18 | Caors 增量重构，Granit/Gneiss 重建采用。 |

## F01.2 依赖基础设施（DPM01–12 Accepted；实施 Planned）

| ID | 契约 |
|---|---|
| DPM01 | 各项目 catalog 声明 name/version/commit/url/sha256/marker/license；角色、来源策略及 ABI 约束由消费方声明。 |
| DPM02 | Parent Target 优先核验；不存在时按显式 PACKAGE 或 SOURCE 模式解析，不静默切换。 |
| DPM03 | 版本相同不等于配置兼容；未知 provenance 或 ABI 配置不能自动视为兼容。 |
| DPM04 | 共享源码缓存按 name+归档 SHA256，构建目录按项目/工具链/配置隔离。 |
| DPM05 | 复用现有锁、staging、校验、rename 发布；完成凭证不是源码树完整性证明，缓存只读约定，严格验收可重新解包。 |
| DPM06 | 缓存根、offline、timeout 显式输入；公共入口无项目根变量或 CACHE 副作用。 |
| DPM07 | 离线缺失或冲突明确失败；不自动删除用户缓存。 |
| DPM08 | 第三方配置由项目 adapter 负责；不全局 FORCE 父工程选项。 |
| DPM09 | Host Tool 与 Target Library 分开解析，交叉编译不得执行目标二进制。 |
| DPM10 | 固定归档优先；submodule/FetchContent 可按显式来源使用，不跟随浮动分支。 |
| DPM11 | Caors bootstrap 由宿主显式源码路径或已安装 Build package 提供；不依赖尚未加载的 resolver。 |
| DPM12 | 升级独立审查版本、摘要、许可证、ABI、平台和消费者；记录实际解析来源。 |

源码证据：固定 99db6521cfff3004f43a301811e7e816f4dafc9e 的 cmake/caors_dependency_cache.cmake 完整读取。已有 name/hash 锁、归档 SHA256、单根目录与 marker、完成凭证、staging 发布、离线失败及受限清理。命中已解包目录只检查凭证与 marker，不重新校验全部文件；当前依赖 CAORS_ROOT_DIR 及全局 CACHE 选项，需按 CMB03/13 增量解耦。未执行 CMake。

## F01.3 Target 与传递依赖

| ID | 契约候选 |
|---|---|
| TGT01 | Logical Module、CMake Target、Physical Library、Runtime Instance 分离；不按组件机械拆 DLL。 |
| TGT02 | PUBLIC/PRIVATE/INTERFACE 按实际编译及链接使用要求选择；公开头所需依赖必须传播。 |
| TGT03 | STATIC 的 PRIVATE 链接依赖可能进入最终链接闭包；安装包必须解析所需 Target。 |
| TGT04 | INTERFACE 表达使用要求及逻辑组件，不承诺物理隔离；聚合 Runtime 不证明最小二进制。 |
| TGT05 | OBJECT 仅用于内部编译组织；对象只进入一个预期物理所有者，显式验证 usage requirements、PIC 与符号。 |
| TGT06 | Native Host/Gameplay 共享必要 Caors/Gneiss Runtime；禁止静态副本冒充同一身份域；Web 静态组合。 |
| TGT07 | 直接使用的依赖直接声明；不得依赖偶然传递 include/link；公共头独立编译。 |
| TGT08 | Build/Install Tree 使用一致的 namespaced 消费入口；真实 Target 通过 ALIAS/EXPORT_NAME 映射，不重复构建。 |
| TGT09 | 组件 Package 只解析请求组件的必要闭包；不因聚合入口强制 GLM/GPU/SDL/Editor 进入无关消费者。 |
| TGT10 | Werror 等私有策略不传播；ABI 必需宏与特性通过 usage requirements；Sanitizer 最终链接另验。 |
| TGT11 | 真实依赖 DAG 不允许领域循环；共享物理库不能掩盖逻辑层违规。 |
| TGT12 | 验收独立/组合/安装消费者、静态最终链接、共享导出、跨 DLL 状态、Headless 与可选组件关闭。 |

候选实施方式：Caors 保留现有聚合物理 Runtime 与组件 Target，按消费者证据局部调整；Granit GPU Core 与 Backend/Integration 分层；Gneiss World/Physics/Rendering/Editor 按实际依赖切分，Headless 不链接 Granit。物理库数量与实际导出名待核验。不新增万能 Target 创建函数。未执行 CMake。

## F01.4 第三方类型与公共 API

| ID | 契约 |
|---|---|
| API01 | 按语义、寿命、ABI 与平台边界选择 native alias / domain abstraction / explicit native interop / private implementation，不机械包装。 |
| API02 | GLM 保留原生别名及统一配置；公共基础数学类型按 CNP15 位于 caors 根 namespace，算法可按 CNP16 分组；逻辑序列化与 GPU packing 独立，遵守 CMA01–48。 |
| API03 | EnTT native entity 私有；公开 entity_id 遵守 GWE/EA，不另建平行实体分配器。 |
| API04 | 复用 EnTT view/group 的合法同步查询能力；不得公开无约束 registry，显式 unsafe 授权仍遵守结构安全点。 |
| API05 | Jolt BodyID、BodyInterface、Shape 等默认内部；领域身份及显式数学转换遵守 Physics/CMA。 |
| API06 | SDL_Window* 可在可选 Surface Integration 边界借用，宿主拥有窗口；不恢复 Granit Window。 |
| API07 | VkImage/WGPUTexture 等仅在可选 backend-specific interop 暴露；核心 API 不依赖后端头。 |
| API08 | Native interop 首版优先受控借用；导入/导出所有权、同步、状态、设备代次及释放另行设计，不默认允许。 |
| API09 | ImGuiContext* 可在可选 UI integration 借用；宿主负责 context/input/lifecycle，Granit 负责渲染适配。 |
| API10 | Parser/Importer/Allocator 实现类型默认私有；公共结果使用领域值，错误及借用寿命明确。 |
| API11 | 公开第三方类型即公开编译依赖；验证版本、宏、布局、CRT/STL、模块寿命及安装闭包；不把 native handle 持久化。 |
| API12 | 验收公共头独立编译、无关组件关闭、跨 DLL、失效借用及 native interop 同步；具体 API 签名不冻结。 |

以上已确认，不覆盖已确认 GWE/EA、GRO、GWP、CMA 契约；原任务编号不变。

## F01.5 Native / Web 平台差异

| ID | 已确认契约 |
|---|---|
| PLT01 | 核心领域语义一致，平台实现和能力可不同；不以功能完全相同为目标。 |
| PLT02 | 平台身份、工具链能力、构建启用、运行时能力分别表达；未知不视为支持。 |
| PLT03 | GLM/EnTT/Jolt 优先同一源码 pin；平台配置显式，Jolt Web 单线程实际可用性待验收。 |
| PLT04 | Web 单线程为 P0；不阻塞等待、忙循环或假定 co_await 自动让出；宿主主动推进。 |
| PLT05 | Jolt 保持自身 Jobs 接口；Web 采用经验证的单线程执行路径，不强制接入 Caors Jobs；不可分割 step 测量。 |
| PLT06 | SDL3 仅平台适配；浏览器事件循环、权限、页面生命周期由宿主处理；不恢复 Granit Window。 |
| PLT07 | 启用真实渲染时，Native 仅 Vulkan，Emscripten 浏览器仅 WebGPU。按目标构建选择单一后端，运行时查询实际设备能力，不跨 API 回退。 |
| PLT08 | 必需能力缺失明确拒绝；可选能力仅按明确产品策略降级，不静默更换语义或 backend。 |
| PLT09 | Native Gameplay DLL 与 Web 静态注册共享注册契约，不要求 Web 动态加载；保留模块代码寿命规则。 |
| PLT10 | Host shader/cooker 工具与 target runtime 独立构建；产物 profile 明确目标格式、能力和版本。 |
| PLT11 | Web threads/SIMD 为独立增强配置；线程部署条件与 SIMD 支持实际验收，不影响单线程基线。 |
| PLT12 | 按平台记录 configure/compile/link/run/functional；浏览器真实运行与 Node 测试分别记录，禁用能力及 Headless 边界验收。 |

目标矩阵：Native Vulkan、SDL3 host、Jolt 并行、动态 Gameplay；Emscripten Browser WebGPU、浏览器适配、Jolt 单线程、静态 Gameplay。共同 GLM/EnTT pin；Editor 默认 Native，Web Debug UI 可选。Host Tools 不链接入目标 Runtime。以上不冻结具体依赖版本，不证明 Web Jolt/SDL3/WebGPU 已通过；遵守 CPB39–50、E01/E02、DEP/DPM/TGT/API。实施映射沿用Granit/Gneiss 平台及消费者任务，不新增编号。

## F01.6 许可证及发布打包

| ID | 已确认契约 |
|---|---|
| PKG01 | Source、Build Infrastructure、Development、Runtime、Host Tools 为逻辑交付类别，按产品组合，不强制五个归档。 |
| PKG02 | CaorsBuild 与 caors-core 独立发布和版本化，纯 CMake 独立安装/消费，不启用 C/CXX、不下载 Runtime 依赖；可重定位。 |
| PKG03 | 各项目独立版本、Tag、源码 pin、发布责任；组合产品记录实际依赖闭包，不以文档归档版本代替软件版本。 |
| PKG04 | Catalog 许可证字段仅为声明；按实际固定源码核验许可证原文、版权、NOTICE、修改及再分发义务；未知阻塞相关发布。 |
| PKG05 | 按实际交付闭包生成第三方清单，区分源码、静态链接、动态库、工具及未分发开发依赖；静态链接不免除义务。 |
| PKG06 | Manifest 记录项目版本、commit、目标平台/架构、工具链、ABI、构建配置、组件、依赖 pin/摘要、文件清单及文件 SHA256（归档自身摘要置于外部清单，避免自引用）；不含秘密或机器私有路径。 |
| PKG07 | Source 可提供精简源码包及可选离线依赖包；离线验收明确依赖准备条件，不宣称精简包自包含。 |
| PKG08 | Development 包包含实际公共头、链接产物、导出 Target 和必要依赖；Runtime 仅交付运行闭包；Windows DLL/import lib 分离，调试符号可选独立。 |
| PKG09 | Host Tools 按宿主平台分发，Target Runtime 按目标平台分发；Web wasm/js/资源及部署要求作为完整产品验收。 |
| PKG10 | 固定输入与构建记录为基线；字节级可复现需独立重复构建比较，不以 SHA256 或 pin 代替证明。 |
| PKG11 | 安装前缀迁移、独立消费者、静态/共享最终链接、离线构建、许可证清单及归档摘要验收；失败不发布。 |
| PKG12 | 复用 Caors Package 辅助机制，不统一三个项目的发布策略；沿用下游发布任务，不新增编号。 |

实施候选：CaorsBuild 纯 CMake 安装入口；每个归档包含适用 LICENSE/NOTICE 与 manifest，归档自身摘要放外部清单避免自引用。许可证清单按实际分发内容核验，SPDX/SBOM 可选，不强制新工具。发布流程保留历史证据，未核验具体第三方许可证原件及实际构建，不声称已通过。

## 消费方平台条件

沿用原 CPB 编号。下列条款用于检查宿主组合、平台差异和分发行为。

| 条款 | 消费要求 |
|---|---|
| CPB34 | 版本或配置不兼容明确失败，不静默创建第二份冲突依赖；不新增跨项目万能 Dependency Manager。 |
| CPB35 | Package Version 不等于 ABI 保证；区分 Source/Binary/Runtime Identity/Protocol Compatibility；同版本同工具链受控 C++ ABI，影响共享布局、调用、内联及运行时行为的配置兼容；允许轻量 ABI/Build Info 检查，在普通 C++ 调用及注册前拒绝不兼容模块，不建立通用 ABI Reflection Framework。 |
| CPB36 | 统一 GLM 与 ABI 配置 |
| CPB37 | 优先审计 Build Info |
| CPB38 | 遵守 模块卸载前排空回调的代码寿命约束 |
| CPB39 | Web 单线程首版基线；Async 保留真实异步完成，Coroutine/Jobs 不等于后台线程；CPU 工作须考虑宿主执行预算；实际可分片任务协作让出宿主，不假定立即 Ready 的 await 会 Yield；不可分割调用须测量，不新增全局 Frame Budget Scheduler |
| CPB40 | Web Threads 可选 |
| CPB41 | Web SIMD 可选；架构、工具链、构建启用与运行时支持分离，不预建通用 SIMD Dispatch Framework |
| CPB42 | Native/Web 生命周期统一 |
| CPB43 | 无异常正常失败与取消观察；真实可执行错误路径；不全局强制下游异常、RTTI、SIMD 配置，按公共 ABI 与 Usage Requirements 传播 |
| CPB44 | Web 不强制动态插件 |
| CPB45 | Static/Shared 分别验收 |
| CPB46 | Install Consumer Test；保留现有 Include 路径及增量策略，公共头独立编译；必要 Installed Detail 与纯私有头分离。按需聚合头及模板组织，不机械改名。生成头默认位于 Binary Directory；公共接口所需生成头按相同逻辑路径安装，私有 Backend 配置不公开。Build Configuration 与 Runtime Capability 分离。各物理库管理 Export Macro，粒度与名称待实现复核，导出不等于 ABI 稳定。Build/Install Tree 公共 Include 与消费者接口一致，不导出源码根或私有路径，正确声明传递编译及链接依赖；独立安装消费者验证可重定位、必要生成头、依赖、已承诺 Static/Shared 和 Headless 边界，不新增复杂 Packaging Framework。 |
| CPB47 | 跨项目依赖复用验收；检查直接及传递 Target 依赖、公共类型语义及内部逻辑分层，最小消费者编译链接及适用运行测试；Static/Shared/Auto 不变，Export Macro 按物理库确定；不为隐藏依赖强制 PImpl。 |
| CPB48 | 未执行测试不标记通过；验证独立构建、共享依赖解析及不兼容拒绝；Native Gameplay 验证跨 DLL 类型身份、Capability、指定 Registry 注册、分配释放、日志、执行设施、ABI 拒绝及关闭代码寿命；按平台记录实际证据。 |

CPB49：CMake 与 C++ 探测独立并验证一致性；各 Target 自行选择源文件、依赖及编译链接选项；不建立万能构建框架。探测模块应支持源码与安装消费者，避免目录变量作用域及全局副作用；通用 Detection 与项目 Build Validation 逻辑分离，增量扩展现有模块，不机械改名或将 Caors 自身限制施加给仅查询平台的消费者。

CPB50：AUTO 优先遵守宿主明确配置（包括 BUILD_SHARED_LIBS），无宿主选择时目标默认 Native Desktop/Android Shared、Web Static；iOS 按部署核验，未知平台要求明确配置。合法显式 Static/Shared 保留，不支持的组合明确失败。Native Gameplay 共享必要 Runtime，不冻结共享库数量。 粗粒度 Shared Runtime 优先作为部署候选，保持独立消费者边界。
