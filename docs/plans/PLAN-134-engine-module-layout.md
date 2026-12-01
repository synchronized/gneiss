<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->
# PLAN-134：引擎模块目录迁移

2026-12-01 暂停。迁移起点为 `a6ccd0af`，最后一次目录迁移为 `1933c9dd`，已完成部分随 [0.53.0](../versions/0.53.0.md) 交付。后续阶段待新一轮架构设计确定。[ADR-135](../decisions/ADR-135-engine-module-layout.md) 记录原定物理边界，[目录设计](../design/r09/engine-module-layout.md) 给出旧目录与目标所有者。

## 实施顺序

| 阶段 | 工作与依赖 | 可独立验证的退出条件 |
| --- | --- | --- |
| A 基线与 Base | 先盘点共享库、静态库、独立 Web 任务工程、测试夹具和边界检查。把 Base 构建入口、六个实现、仓内头及消费者迁到 engine/base，保留 gneiss::base 与导出定义。 | 从新路径编译并链接；跨编译单元身份和名称池行为仍成立；旧 include 不再用于构建；共享和静态配置均验证直接消费者。 |
| B Math、Core | 在 Base 的 include 传播规则验证后迁 Math 和现有 Data。Data 的值、编辑和路径归 Core。旧数学 kind 仍有调用者时显式保留 Math 依赖。 | Core 可独立链接，值编辑、整批失败及路径测试通过；头文件检查与生成入口指向新路径。 |
| C Meta、Serialization | 平移已存在的 Meta、格式无关遍历、JSON 目标，显式连接 Core；按模块更新消费者与边界测试。 | 反射注册、属性路径、JSON 往返与独立宿主通过，JSON 第三方头仍局限于适配实现。 |
| D 基础服务 | 迁移日志、事件、平台窗口、子进程、动态库和 IPC；把协程与调度器归入 Async。沿 VFS 挂载到 IO 请求追踪原 files 的职责。 | 验证窗口与进程关闭、IPC 往返、异步取消及在途文件请求回收；协议模式仍由顶层 protocol 拥有。 |
| E 资产与运行世界 | 先迁 CPU 资产和加载，再迁场景组合、World 实例化、Render 上传与释放，最后接入 Input 和 Application。每条链迁完后清除对应旧源文件与链接依赖。 | 场景及 Prefab 加载、项目组件编辑、Runtime 快照、资源释放和 Editor 联调通过，宿主无需直接包含后端头。 |
| F 总验收 | 清理旧构建路径、生成规则与安装脚本，逐项对照仓内头、部署清单和独立工具。更新现状说明。 | 全量构建与 CPU/GPU 回归、共享/静态消费端、可用平台的独立构建通过。记录实际验证平台与剩余缺口。 |

## 旧 core 目录迁移清单

阶段 A 完成时（`e8121b4f`），旧仓内头位于 `engine/include/gneiss/engine/core/`，实现和构建入口位于 `engine/src/core/`。下表中的旧路径相对这两个根目录。迁移后由所属模块提供 `engine/<模块>/include/gneiss/<模块>/` 下的仓内头，私有实现随目标进入该模块的 `src/`。

| 阶段 | 旧入口 | 迁移工作与验收 |
| --- | --- | --- |
| B1 | `math/`、`traits/` | 将数学头、相机与变换实现及 `gneiss_math` 构建入口迁到 `engine/math/`。拆分 `type_identity.hpp` 对数学头的依赖，通用名称和身份定制点归 Base，数学特化随 Math 提供。检查使用特化的翻译单元，验证 `gneiss.math`、`gneiss.core-identity` 及渲染数学消费者，确认 Base 可独立包含。 |
| B2 | `data/` | 将 `value.cpp`、`value_edit.cpp`、值与编辑接口、`property_id.hpp`、`property_path.hpp` 和导出头迁到 `engine/core/`。由新目录构建同一份实现，保留现有 `gneiss::data` 链接入口、导出宏和数学值依赖。切换 Meta、值测试及独立 Meta Web 工程，连同直接编译两个实现的分配失败夹具一起更新。 |
| C | `meta/`、`serialization/` | 分别迁到 `engine/meta/` 和 `engine/serialization/`。逻辑值路径由 Core 提供，原生对象的路径解析随 Meta 迁移。保留 JSON 独立目标，以反射路径访问、JSON 往返及独立宿主验证。 |
| D | `events/`、`logging/`、`tasks/` | Signal 与接口目标迁到 `engine/events/`，日志服务和直接编译日志实现的测试夹具改用 `engine/logging/`，调度器与协程归 `engine/async/`。同步切换独立任务 Web 工程，验证事件连接、日志关闭与任务取消。 |

阶段 B 按 B1、B2 顺序实施。B2 退出前，用只链接值模块目标的消费者在共享和静态配置下编译、链接并执行一次路径编辑。运行 `gneiss.value`、`gneiss.value_edit` 及适用配置的分配失败测试，验证整批编辑失败后原值保持完整。检查桌面和 Meta Web 构建、单头编译清单与边界检查，确认均已移除旧 Math、Data 的源码和包含路径。新值模型、Storage 和 Arena 仍按各自功能设计实施。

以下旧入口跨越多个消费者，随对应阶段确定最终位置。

- **D 至 E，诊断。** `diagnostics/timing.hpp` 和 `profiling.hpp` 同时服务于调度器和主循环。迁移时区分共用计时工具和 Application 的主循环统计，验证 Async 可独立构建。
- **E，资产与运行世界。** 沿 Mesh、Texture 和资产索引的读写链路确定 `binary_reader.hpp`、`binary_writer.hpp` 的归属。沿 World 和 Render 两处资源表的创建与销毁核对 `rid_table.hpp` 的共享归属，以二进制往返和过期 RID 检查验收。
- **F，版本与构建收尾。** 一起核对 `version.hpp`、`version.cpp`、`build_version.h.in`、生成头路径和部署清单，验证版本消费者，检查旧根路径的剩余引用。

## 迁移边界

阶段 A 的首个可独立提交单元是让新模块目录拥有生产实现与 CMake 目标，然后切换头和所有 include 消费者；中间状态须保留旧头所在目录的传播。每次移动同步修改生产和夹具构建，防止单例状态被重复编入宿主。

PLAN-133 继续负责注册表发布、句柄寿命和默认表退出。R09 的 Any、Core Value、持久化契约分别按其功能计划验收。此计划处理物理归属和表达既有依赖的构建边界。遇到由双向依赖引起的所有权调整时，先记录具体消费者与关闭顺序，再变更构建图。纯搬迁保留协议、文件格式和导出行为。

当前工程提供仓内 C++ 接口；安装验证按既有部署清单实施。Web 或其他工具链无法运行时，写明未验证平台。文档中的阶段完成状态须对应一次实际构建或测试记录。

## 阶段 A 进度

Base 的六个生产实现和 CMake 入口已迁至 engine/base，桌面主工程与独立 Web 任务工程均从新目录构建。边界检查覆盖新实现目录，并有 Base 引用 World 应被拒绝的反例。Windows Clang Debug 共享构建通过类型身份、跨模块身份和两项边界测试；静态构建通过两项身份测试。Emscripten 独立工程完成编译并通过浏览器任务冒烟测试。

阶段 A 已完成。14 个仓内头统一从 `<gneiss/base/...>` 包含，`gneiss::base` 只传播本模块的仓内头目录。构建输入中已清除旧 include。Logging、IO、窗口等目标自行暴露所需接口目录；独立 Meta Web 工程也从新位置构建 Base。边界检查同时覆盖 Base 头与实现。

Windows Clang Debug 共享和静态全量构建、安装及各自的独立 Base 链接消费者通过。消费者用仓内头编译，链接安装包导出的目标。14 个头各自通过 C++20 单头编译。共享配置通过 218 项 CPU 与 25 项 GPU 测试，静态配置通过两项身份测试。一次与静态构建并行的 CPU 回归出现两项 Editor 超时，构建结束后整组复跑通过。Emscripten 任务宿主通过浏览器冒烟测试，Meta Web 三项测试通过。

## 阶段 B 进度

B1 已迁移 Math 目标、全部仓内头、实现和消费者。Base 独立提供静态类型身份定制点，Math 在对应类型头中提供七个既有身份特化。Windows Clang Debug 共享全量构建通过，静态配置通过类型身份、数学、法线与场景投影四项测试。两个 Base 身份头和六个 Math 头通过 C++20 单头编译，独立 Meta Web 工程通过三项测试。

B2 已完成。值、属性路径和批量编辑由 `engine/core/` 构建，五个仓内头均通过 C++20 单头编译。共享和静态配置中，路径编辑测试仅链接 `gneiss::data`，覆盖成功编辑和整批失败后原值保持完整。分配失败夹具直接编译新目录的实现。最终 Windows Clang Debug 共享构建通过 218 项 CPU 和 25 项 GPU 测试，静态配置通过四项值与分配测试，独立 Meta Web 工程通过三项测试。阶段 B 已完成。

## 阶段 C 进度

阶段 C 已完成。桌面和独立 Meta Web 工程从 `engine/meta/`、`engine/serialization/` 构建。消费者通过 `<gneiss/meta/...>`、`<gneiss/serialization/...>` 取得仓内头。Serialization 私有使用 Meta 的实例读写协议，资产文件适配器和分配失败夹具私有使用 JSON 适配头。内存归档测试单独链接 `gneiss::serialization`，JSON 往返由独立适配目标提供。

59 个仓内头均通过 C++20 单头编译。Windows Clang Debug 共享构建通过 218 项 CPU 和 25 项 GPU 测试，静态构建通过 9 项定向测试，覆盖类型注册、反射路径、格式无关归档及 JSON 往返。独立 Meta Web 宿主通过 3 项测试。

## 阶段 D 进度

Events、Logging 与 Async 已分别迁入 `engine/events/`、`engine/logging/` 和 `engine/async/`。World 与编辑器使用同一 Signal 接口，日志服务和输出适配仍分别构建。调度器与协程共用 Async 的仓内头目录，沿用 `gneiss::tasks` 链接入口。调度器实现私有包含与主循环共用的诊断头。旧 `engine/src/core/CMakeLists.txt` 的最后三个模块已移出，版本实现仍由 Engine 直接构建。

15 个仓内头通过 C++20 单头编译。Windows Clang Debug 共享构建通过 218 项 CPU 与 25 项 GPU 测试，静态配置通过 10 项定向测试，覆盖信号连接寿命、日志队列与关闭、任务取消及主循环唤醒。独立 Emscripten 任务宿主在 Chrome 中通过协作调度测试。

下一批迁移窗口、子进程、动态库和 IPC，再沿挂载与文件请求链路处理 IO、VFS 的归属。
