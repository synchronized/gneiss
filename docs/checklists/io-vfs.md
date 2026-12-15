<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# IO 与 VFS 验收

对应[重建任务](tasks.md) 070–080。按[构建指南](../guides/building.md#文件读取与挂载)分别检查默认配置、原生扩展和浏览器。
下表覆盖 [IO](../design/io.md) 与 [VFS](../design/vfs.md) 的 136 条契约。范围含首尾编号。源码审查、可执行检查和其他领域的责任分开列出。

## 读取与所有权

对照 [file.hpp](../../engine/src/infrastructure/io/file.hpp)、[file.cpp](../../engine/src/infrastructure/io/file.cpp) 和 [IO 测试](../../tests/integration/caors/io.cpp)。运行 `gneiss_io_test`。

| 契约 | 检查方式与判定条件 |
| --- | --- |
| IOC01–09 | 审查[构建目标](../../engine/CMakeLists.txt)。IO 仅依赖基础设施及可选原生后端。VFS 在其上定位文件，来源通过共享的多态状态提供字节。无资产身份解析。 |
| IOC10–12 | 在父句柄释放后读取子区间。拒绝非随机来源和越界区间，压缩条目不在首版范围内。 |
| IOC13–17 | 对照未知长度、空文件、仅完整读取和仅区间读取。已知大小不保证内容不变，原生测试在打开后截断文件。 |
| IOC18–22 | 审查[应用停止顺序](../../engine/src/application/application.cpp)。卸载及关闭挂载表后读取旧文件，应用停止后读取失败。检查解码留在 Caors 执行域。 |
| IR01–06 | 以两字节短读拼接结果，验证提前 EOF、加法溢出、空区间、未知大小的上限探测及错误不返回残片。 |
| IR07–13 | 验证冻结、切片地址、最后一次释放和独立复制。审查写入区仅在底层回调完成后复用。 |
| IR14–16 | 原生延迟测试与浏览器慢响应测试检查等待者取消后的回收。无借用调用者缓冲的读取接口。 |
| IR17–21 | 检查切片不重复计费、预算不足立即失败、运行时单次限制及调用方完整读取上限。固定工作区另行限量。 |
| IR22–27 | 在启动前重置句柄或关闭运行时，分别验证保活与拒绝。批量读取、流、内存映射、独立缓冲池及直接 IO 保持暂缓。 |

## 后端

检查 [Native](../../engine/src/infrastructure/io/native.cpp)、[Range](../../engine/src/infrastructure/io/http.cpp) 和 [Fetch](../../engine/src/infrastructure/io/browser.cpp)。

| 契约 | 检查方式与判定条件 |
| --- | --- |
| IBE01–08 | [原生测试](../../tests/integration/caors/native_io.cpp)用 8 个线程提交打开和读取。检查独立循环、加锁队列、合并唤醒、应用共享和 libuv 私有依赖。 |
| IBE09–15 | 读取跨 64 KiB 的范围，确认首尾内容。检查槽、文件记录和取消标志分离，回调前保留在途引用。[故障测试](../../tests/integration/caors/native_faults.cpp)把不同真实文件映射到同一描述符数值，验证取消时在途引用不被提前释放，重开后读取新内容。 |
| IBE16–21 | [延迟测试](../../tests/integration/caors/native_pressure.cpp)占住单线程池并提交 48 次读取，核对多余请求返回 busy。原生测试占满 64 个文件记录并释放重试。检查完成通知通过 Caors 返回。故障测试阻塞首次提交，验证同级顺序和队首被越过八次后的调度。 |
| IBE22–25 | [浏览器专项](../../tests/integration/caors/browser_io.cpp)验证真实 206、200、416、超限、版本变化和取消。模拟传输补测错误 Content-Range。 |
| IBE26–28 | 不启用原生扩展运行内存测试，确认拥有型切片及同步可用结果。 |
| IBE29–31 | 阻塞期间请求停止，确认循环仍在运行。释放阻塞后排空 Caors 和原生关闭回调，检查残留句柄不阻碍退出。注入文件状态查询、读取和关闭提交失败，检查清理及关闭回调报错后不二次关闭。 |

## 路径与来源

对照[挂载表](../../engine/src/infrastructure/vfs/vfs.cpp)、[可信目录](../../engine/src/infrastructure/vfs/directory.cpp)、[文件包](../../engine/src/infrastructure/vfs/package.cpp)和 [HTTP 清单](../../engine/src/infrastructure/vfs/http.cpp)。

| 契约 | 检查方式与判定条件 |
| --- | --- |
| VFC01–03 | 检查 VFS 单向链接 IO。延迟测试从 IO 直接打开文件。 |
| VFC04–09 | 检查自定义 scheme、拥有型路径、大小写、非法 UTF-8、重复分隔符、越根、查询和片段拒绝。 |
| VFC10 | 跨平台同名冲突检测属于 Import / Cooker，须由对应工具另验。 |
| VFC11–16 | 检查命名空间由上层挂载、最长整段前缀、高优先级、同级拒绝及仅 not_found 回退。 |
| VFC17–22 | 核对成功修改递增版本，旧 ID 无法误卸新挂载。捕获后卸载，确认原任务仍可打开，关闭后启动的任务失败。审查锁不跨等待。 |
| VFC23–28 | 检查来源只要求拥有型局部路径的 open，无全局缓存。关闭挂载表不关闭共享运行时。 |
| FP01–07 | 原生目录拒绝设备名、驱动器、尾点等危险段。物理查找遵循宿主大小写及符号链接规则，仅用于可信目录。测试链接到挂载根外的夹具，同时拒绝直接越根。Windows 无符号链接权限时改测目录联接，POSIX 额外验证无写端的命名管道。 |
| FP08–14 | 审查只读映射、共享内存、包与资产语义隔离。无通用容器框架。 |
| FP15–17 | 用内存和原生索引异步构建来源，验证重复项、越界、溢出、格式、截断、大小上限及卸载后读取。 |
| FP18–20 | 检查清单处理与传输分离、空格和百分号编码、重复项拒绝及强 ETag。 |
| FP21–26 | 并发打开与卸载后读取，验证非缺失错误停止回退。审查来源无全局注册或反射依赖。 |
| FP27–28 | 用无窗口宿主读取独立场景文件。资产发布、压缩与高级容器由后续领域验收。 |

## 复验边界

在 Windows Release 构建中可用下列命令重复原生专项。延迟测试依赖 CTest 为独立进程设置的单线程池。

```powershell
ctest --test-dir build/io-uv -C Release -R gneiss_native --repeat until-fail:100 --output-on-failure
```

描述符复用由测试适配器模拟。系统实际分配顺序及其他系统调用故障需在相应环境复验。目录联接与普通符号链接分开记录。
浏览器专项按任务 051 检查无窗口宿主。确认场景实际解码，并在另一请求收到响应头、正文仍未完成时重复停止，排空回调、释放预算并记录各轮耗时。跨域部署另验。
