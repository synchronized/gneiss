<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 文件读取与挂载

无窗口宿主将场景暴露为 `res://` 下的逻辑文件，输入上限为 16 MiB。默认构建通过宿主的同步文件导入创建内存挂载。
如需异步原生文件读取，使用独立构建目录并显式启用 libuv。首次配置需要访问固定源码归档，或在 `vendor/cache/archives` 提供[匹配摘要的缓存](../../cmake/dependencies/libuv.cmake)。

```powershell
cmake -S . -B build/io-uv -DGNEISS_NATIVE_IO=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build/io-uv --config Release
ctest --test-dir build/io-uv -C Release --output-on-failure --no-tests=error
```

原生后端仅用于可信目录，允许操作系统解析符号链接。逻辑路径区分大小写，物理文件按宿主规则查找。
打开时保留只读文件描述符和当时的大小。读取按显式偏移提交，单块最多 64 KiB。文件被截短后，跨越新文件尾的读取返回 `truncated`。
单个应用的循环有 4 个执行槽、32 个待处理位置和 64 个文件记录。队列或记录已满时返回 `busy`。
`read_at_async` 和 `read_all_async` 的最后一个可选参数为 `io::priority`，可取 `background`、`normal`（默认）或 `urgent`。
原生后端只对排队中的请求排序，打开文件按普通优先级排队。同级按提交顺序发起。队首被越过八次后优先发起，避免长期饥饿。
调度提示不保证完成顺序，不抢占在途读取。内存和浏览器直接沿用各自的执行方式。
单次逻辑读取上限和动态缓冲总预算默认各为 64 MiB。聚合短读会同时占用中间块和目标缓冲，实际可读大小还取决于预算余量。
关闭项目时停止挂载接纳。应用停止时继续推进完成通知，直至请求、描述符关闭回调和循环排空。
原生构建可在停止后检查 `application::native_close_failed()`。异步关闭提交失败时循环尝试同步关闭一次。关闭回调报告失败时记录错误，不重试可能已复用的描述符。

## 挂载未压缩文件包

将包文件和索引分别打开为 `io::file_handle`。索引也可取自包文件的 `subrange`。
在 Caors 任务中调用 `co_await vfs::package_async(parent, index)`，成功后将结果传给 `mounts.mount(prefix, priority, *provider)`。
保存成功返回的 ID，用于同一张表的 `unmount(id)`。重新挂载相同前缀会产生新 ID。

[内部索引](../../engine/src/infrastructure/vfs/package.cpp)使用 UTF-8 和 LF，首行为 `GNEISS-VFS-1`。
后续每行依次为十进制字节偏移、长度和局部路径，以单个制表符分隔，末行也需换行。
偏移相对父文件起点。索引上限 1 MiB、16384 项。规范化后重名、越界、整数溢出或截断会使整个索引失败。
该格式仅用于仓内只读挂载，不承诺发布兼容性。检查步骤见 [IO 与 VFS 验收](../engineering/checklists/io-vfs.md)。
