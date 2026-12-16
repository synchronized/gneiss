<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 第三方软件声明

新根工程使用 [CaorsBuild 0.1.0](https://github.com/synchronized/caors-build/tree/v0.1.0)（MIT，构建工具）和 [caors-core 0.16.0](cmake/dependencies/caors_pin.cmake)（MIT）。可选的 [libuv 1.52.1](cmake/dependencies/libuv.cmake)（MIT）私有静态链接到原生文件后端，分发时保留上游许可证。默认只依赖 Caors，宿主可使用标准库有界导入文件。
采用 libuv 是为了在独立循环上完成异步文件操作和关闭回调，避免在 Game 域阻塞读取。浏览器不依赖 libuv。

## 旧版第三方声明

隔离前的 Gneiss Runtime 源码或二进制包含下列第三方软件。安装树在 `share/doc/gneiss/licenses` 中保留
对应许可证原文；版本由仓库锁定提交决定。

| 软件 | 版本 | 用途 | 许可证 |
| --- | --- | --- | --- |
| GLM | 1.0.1 | 内部向量、四元数和矩阵运算 | MIT（双许可中选择 MIT） |
| EnTT | 3.15.0 | ECS 与同步对象通知的内部实现 | MIT |
| spdlog | 1.15.3 | 同步文件日志输出适配器（宿主/测试构建，尚未替换 Runtime 输出） | MIT |
| libassert | 2.2.1 | 内部断言及表达式诊断 | MIT |
| cpptrace | 1.0.4 | libassert 的栈回溯依赖 | MIT |
| yyjson | 0.12.0 | JSON 解析与写出 | MIT |
| libspng | 0.7.4 | PNG 解码 | BSD-2-Clause |
| miniz | 3.1.2 | PNG 与可选资产块 Deflate 编解码 | MIT |
| libuv | 1.52.1 | 原生线程构建的资产文件 I/O；Editor/Runtime 平台 I/O | MIT |

Granit 是 Gneiss 的外部运行时依赖，由父工程、已安装 package 或锁定源码构建提供；Gneiss 安装树
不复制 Granit 二进制。离线资产工具和 Editor 的可选构建依赖不会随 Runtime SDK 安装；若单独分发
这些工具，应同时携带其构建产物所要求的第三方许可证。

可选离线工具使用锁定提交的 `bc7enc_rdo` BC7 编码与解码核心文件，按 MIT 许可证使用。该依赖只
链接资产工具，不进入 Runtime、Gneiss 安装 SDK 或公共 ABI；单独分发资产工具时必须携带其许可证。

spdlog 以 SHA-256 锁定归档，复用项目离线缓存；仅同步 Sink 的实现私有使用其头文件，
采用 C++20 `std::format`，不引入 fmt、异步线程池或第二个日志队列。
许可证安装为 `spdlog-LICENSE`。替代方案是继续维护自有文件输出与轮转；复用上游输出能力以减少维护，
结构化记录与调度仍由 Gneiss 负责。不安装 spdlog SDK，不改变引擎 ABI。

libuv 在核心原生线程构建中私有内嵌，不向普通公共头或安装 package 暴露其类型和目标。
无线程/Web 核心构建保留标准库文件回退；无需自行维护平台 I/O 是采用 libuv 的主要原因，
原生 API 后端仅作为明确能力缺口的后续备选。本版逐步迁移，异步区间读取仍有既有平台实现。

资产管理器内部实现移植自 Granit `examples/common/assets` 的请求共享、类型 Loader 与只读结果模型，
来源提交 `c9803195cc81d2d1cef55e47f5bcff1c42884ccd`，按 MIT 许可保留原版权。
Gneiss 改用现有 VFS/任务执行器，增加有界分步读取、来源复验、同步发布顺序及关闭语义；
这不是未修改的 Granit 示例 target，也不是 Granit 公共 SDK。原许可证安装为
`share/doc/gneiss/licenses/granit-example-assets-LICENSE`。
核心不链接或获取 CAORS 运行库；资产系统替换不改变公共 C ABI。

基础身份值类型移植自 CAORS Core 提交 `e9c5436287bc07894bf3d01d7ddf4ef007b84521`：
`core/string_name.h/.cpp`、`core/guid.h/.cpp`、`core/type_guid.h` 和
`traits/type_name.h`、`traits/type_identity.h`。按 MIT 许可保留 CAORS 版权，原许可证安装为
`share/doc/gneiss/licenses/caors-core-values-LICENSE`。
实现位于 `src/engine/core`；使用标准库容器和分配器，去除 CAORS 内存模块及容器特化，
名称改为 `gneiss::engine`。另移植同一提交的 `meta/detail/type_identity.cpp` 类型名集中注册机制及
`meta/detail/canonical_type_name.h`，实现为内部 `type_id`；使用标准库容器，
不引入 CAORS 字段反射、能力注册表或资源管理系统。
替代方案是自行实现这些小型值类型；移植保留既有语义与测试边界。仅 Engine 编译实现，
内部消费者重编译后使用；不新增外部库依赖，也不改变公共 C ABI。

GLM 锁定提交 `0af55ccecd98d4e5a8d1fad7de25ba429d60e863`，源码归档由 SHA-256 校验，
通过 `gneiss_math_dependency` 传播给仓内消费者；不构建或安装 GLM SDK。它不增加运行时动态库依赖，
但包含数学值类型的内部 C++ 消费者需要重新编译。替代方案为复制 Granit 数学代码或自建数学库；
选择 GLM 以减少重复算法维护，具体约束见 [ADR-083](docs/decisions/ADR-083-unified-math.md)。

libassert 与 cpptrace 固定版本及归档 SHA-256，复用项目源码缓存和离线开关。
二者静态链接，Engine 私有依赖，不增加运行时 DLL，也不进入普通接口声明。
上游安装规则保留静态库、头文件和 CMake package，供静态 Engine 消费者解析链接依赖；
共享 Engine 的消费者不需要包含这些头文件。许可证另安装为 libassert-LICENSE、cpptrace-LICENSE。
Windows 使用系统 DbgHelp；桌面 Unix 使用运行环境中的 addr2line（macOS 为 atos），
不下载 libdwarf/zstd。Web 配置不启用本地栈展开和符号解析，仍保留表达式诊断。
未启用额外枚举库、上游测试、工具或 C++ Modules。
替代方案是标准 assert 或自写诊断；选择 libassert 是为了表达式操作数和调用栈信息，
不替代业务错误码、日志服务或无分配的 fatal 路径。
