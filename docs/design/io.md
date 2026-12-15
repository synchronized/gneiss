<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 区间读取与缓冲所有权

[目标设计](README.md) · [虚拟路径、挂载与文件来源](vfs.md) · [宿主、执行域与关闭](runtime-lifecycle.md)

取消读取后仍可能发生底层写入。调用方需要分别确定结果交付时间和缓冲可回收时间。

## 架构边界

Asset 将资产身份解析为 Artifact Location，VFS 将逻辑路径解析为 File Handle，IO 执行字节读取。Provider 负责定位，Backend 负责实际读取。Native 使用 libuv，Web 使用 Browser Fetch，Memory 为内存来源。Package Provider 可组合 Parent File Handle；不重复实现各后端的 Package 逻辑。CPU 解码、解压走 Caors 计算设施。

## File Handle 与能力

File Handle 是共享拥有 File State 的值类型，不是非拥有 View。首版允许 File State 虚函数多态。候选接口（非已验证 API）：

```cpp
class file_handle {
public:
    bool valid() const noexcept;
    void reset() noexcept;
    file_capabilities capabilities() const noexcept;
    std::optional<file_size> size() const noexcept;
private:
    std::shared_ptr<file_state> state_;
};
```

能力模型包括 known_size、random_access、read_all；writable 仅预留，不改变首版只读范围。能力在打开后稳定；后端无法兑现时返回错误，不静默降级。Native Error 在 Backend/Adapter 边界显式转换，保留必要诊断原因；上层仅在处理语义需要时转换（B05-D03）。未知大小使用 nullopt，空文件大小为 0。Size 不保证内容快照；资产版本一致性由不可变 Artifact 或版本验证负责。

打开成功不保证获得可信的逻辑大小。已知大小时仍须严格检查范围。未知大小时的读取边界规则见本页「Read API 与 Buffer Ownership」。

## Subrange

Subrange File State 持有 Parent File Handle、base_offset、length；读取前检查子区间边界和整数溢出，再转换为 Parent Offset。未压缩 Entry 优先支持；块压缩可由 Chunk-aware State 处理，整体压缩可完整解压为 Memory File 或只支持完整读取。不能虚报随机访问能力。

## 生命周期

Application 拥有 IO Runtime；Project 拥有自己的 VFS Mount/Provider 绑定。关闭 Project 不关闭共享 IO Runtime。File State 由 Handle 和在途操作保活；Runtime 关闭后残留 Handle 安全拒绝读取，不访问已销毁后端，也不反向保活整个 Runtime。关闭先停止接纳，Drain 后端请求和完成通知，再释放后端。Lazy Task 包装在调用时捕获 File State，不能延迟从 this 取值。复用 Caors Task、Result、Executor、Completion、Cancellation 和适用 Buffer 基础设施。

## 已确认契约

| ID | 契约 |
|---|---|
| IOC01 | IO 核心负责字节数据访问 |
| IOC02 | VFS 负责文件命名空间及路径解析 |
| IOC03 | Asset 负责资产身份、内容及版本语义 |
| IOC04 | 保留 file_handle 命名 |
| IOC05 | File Handle 表达逻辑文件，不要求真实 OS 文件 |
| IOC06 | File Handle 共享拥有 File State |
| IOC07 | File State 首版允许虚函数多态 |
| IOC08 | Backend 与 Provider 分离 |
| IOC09 | Provider 可以组合不同 Backend |
| IOC10 | 支持 Subrange File State |
| IOC11 | Subrange File State 保活 Parent File |
| IOC12 | 不强制压缩 Entry 支持随机访问 |
| IOC13 | File Handle 提供 Capability 查询 |
| IOC14 | 区分未知大小与零长度文件 |
| IOC15 | File Capability 在打开后保持稳定 |
| IOC16 | Capability 不代表实际操作必然成功 |
| IOC17 | File Handle 不自动保证内容快照 |
| IOC18 | Application 层拥有 IO Runtime |
| IOC19 | Project 关闭不自动关闭共享 IO Runtime |
| IOC20 | 残留 File Handle 不得访问已销毁 Runtime |
| IOC21 | 优先复用 Caors 通用基础设施 |
| IOC22 | CPU 密集型计算不使用 libuv 文件线程池 |

## 验收与待验证

验证 Native/Memory/HTTP 能力组合、未知大小与空文件、子区间边界及溢出、Parent 保活、能力失效错误、残留 Handle、Project 独立关闭及 Runtime Drain。Caors/libuv/Emscripten API、编译和性能尚未验证。Read API 与 Buffer Ownership 已确认，见下文。

## Read API 与 Buffer Ownership

首版只读，候选签名（Task、Result、Buffer 名称须核对 Caors，不建立通用包装）：

```cpp
task<io_result<shared_byte_buffer>> read_at_async(file_offset offset, file_size size) const;
task<io_result<shared_byte_buffer>> read_all_async() const;
```

部分成功仅在独立操作契约明确允许时成立，不改变严格读取（B05-D07）。严格读取累计底层短读，成功必须获得全部请求字节；EOF 提前到达、取消或错误不返回部分成功。已知大小时检查 offset <= size 且 length <= size - offset；合法零长度返回空 Buffer，超界失败。未知大小仍检查溢出、能力和单次上限；实际 EOF 决定短读错误。关闭后拒绝请求。完整读取受最大响应体和预算限制；未知大小增量申请预算，扩容时同时计入新旧内存，无法限制接收体的后端不提供无界完整读取。

Mutable Buffer 独占拥有可写内存，Operation 保活 File State、Buffer、Backend Request、Completion 和预算。后端停止写入且不存在合法可写别名、同步发布完成后才 Freeze，优先转移所有权而非复制。Shared Buffer 不可变；拥有型 Slice 共享 Backing，原 Buffer 销毁不影响 Slice。小 Slice 可能保活大块内存，调用者可显式复制；不隐式复制。预算跟随实际 Backing，最后一个拥有者释放才归还，不重复计费。预算不足返回明确错误，上层决定驱逐、延迟或重试；不阻塞 Worker。Waiter 取消不等于 Backend 完成或安全释放。

Lazy Task 的公开成员函数为普通包装，在调用时按值捕获 File State，再调用真正协程；实际启动时重新验证 Runtime Admission。不得延迟从 this 读取状态。

```cpp
// 概念实现
return read_impl(state_, offset, size);
```

Asset 决定 Chunk 需求，IO 可合并 Range（考虑读取放大及后端差异），Backend 执行读取。公共批量接口暂缓；保留历史 HTTP Range 合并优化方向。read_into 涉及借用内存取消安全，暂缓；Sequential Stream 独立设计，首版不实现独立 Buffer Pool、mmap、Direct IO。

## IR 契约

| ID | 契约 |
|---|---|
| IR01 | 首版提供 read_at_async 和 read_all_async |
| IR02 | read_at_async 采用严格读取语义 |
| IR03 | Logical Read 可以包含多次 Backend Read |
| IR04 | 严格读取失败不返回部分成功数据 |
| IR05 | 读取前验证 Capability、范围及整数溢出 |
| IR06 | 合法零长度读取返回空 Buffer |
| IR07 | 区分 Mutable Buffer 与 Shared Buffer |
| IR08 | Backend 独占写入 Mutable Buffer |
| IR09 | Backend 不再写入后才能 Freeze |
| IR10 | Freeze 优先采用无复制所有权转移 |
| IR11 | Shared Buffer 支持拥有型 Slice |
| IR12 | Slice 默认共享 Backing，不隐式复制 |
| IR13 | 支持显式独立复制 |
| IR14 | IO Operation 保活 Backend 使用的 Buffer |
| IR15 | Waiter 取消不代表 Buffer 可以释放 |
| IR16 | 首版暂不提供 read_into_async |
| IR17 | Budget 跟随实际 Backing Allocation |
| IR18 | Shared Buffer 和 Slice 不重复计费 |
| IR19 | IO 不直接负责资产缓存驱逐 |
| IR20 | 完整读取必须具有明确的内存及大小限制 |
| IR21 | 不阻塞 Worker 等待内存预算 |
| IR22 | 公共批量 Range Read 接口暂缓 |
| IR23 | Asset 决定读取需求，IO 负责读取优化 |
| IR24 | Lazy Task 包装在调用时捕获 File State |
| IR25 | 实际启动 IO 时重新验证 Runtime Admission |
| IR26 | Sequential Stream 作为独立扩展方向 |
| IR27 | 首版不实现独立 Buffer Pool、mmap 和 Direct IO |

## 验收条件

验证零长度、越界、溢出、未知大小、底层多次短读、提前 EOF、取消与完成竞争、Freeze 可见性、Slice 保活与独立复制、预算不足及扩容峰值、Lazy Task 在 Handle reset 后启动、Runtime 关闭后启动。验证后端仍写入时取消 Waiter 不释放 Buffer。Caors API、libuv 行为及 Web 限额实现尚待源码、编译和压力测试。IO Backend Execution Model 见下节。

## IO Backend Execution Model（已确认）

Native Backend 由 Application IO Runtime 拥有独立 libuv loop、线程、线程安全提交队列及 wakeup handle。其他线程提交拥有型请求，loop 批量提取；uv_async_send 可能合并通知，队列才是事实来源。Open/Read/Close/Cancel 由 loop 协调，libuv 文件线程池不承担 CPU Decode。平台实现不暴露 libuv 类型。

Logical Read 的 Created、Queued、Submitted、Backend Completed、Finalizing、Terminal、Releasable 是逻辑进度，短读可循环提交；取消请求独立。每次底层请求完成后清理 uv_fs_t 资源再复用。同步提交失败也必须完成清理。Waiter 可提前取消，实际请求、File State、Buffer 和预算仍保活至安全释放。uv_cancel 仅尝试取消，不能假定成功。回调只处理必要状态，通过 Caors Completion 交付，不默认 inline 执行用户代码。

Native File Record 由 Backend 管理，FD 不是稳定身份；最后使用者释放时通过可靠清理路径关闭，Runtime shutdown 可主动关闭剩余记录。残留 File State 仅保留安全关闭状态，不反向保活 Runtime。接纳、关闭与 wakeup 的竞争必须同步；具体控制块实现待验证。

Pending、In-flight、Open File、Backing Budget 和单次大小分别限制。允许先排队轻量 Metadata，获得 slot 后申请预算并分配 Buffer；预算不足明确失败，不阻塞 Worker。保留历史 I16 优先级契约，具体排队策略未冻结。

Web 使用浏览器异步设施；206 验证 Content-Range 和实际长度，200 不直接当作 Range 成功，416 返回范围错误。完整下载模拟随机访问须在打开阶段明确且有界。强 ETag 等版本验证与不可变 Artifact URL 优先；未知大小响应必须具有可执行接收上限，考虑 JS/WASM 复制。Memory Backend 可直接返回拥有型 Slice；异步接口允许同步完成。

Shutdown：停止普通接纳 → 取消 Pending → 请求取消在途操作 → 持续推进 loop 并 Drain → 关闭 FD → 关闭 loop handles 并处理回调 → 检查 loop close 成功、结束线程 → 释放 Backend。不能仅 uv_stop 后销毁。Caors 保持可用直至必要 Completion 和清理结束。

| ID | Accepted / Pending Verification |
|---|---|
| IBE01 | Native Backend 使用独立 libuv Loop Thread |
| IBE02 | libuv 不承担通用 CPU 计算调度 |
| IBE03 | Application 共享 Native IO Backend |
| IBE04 | libuv 类型不暴露给 VFS 和 Asset 层 |
| IBE05 | Native Backend 通过线程安全 Submission Queue 接纳请求 |
| IBE06 | 首版不强制 Lock-free Queue |
| IBE07 | Wakeup 不承担请求存储职责 |
| IBE08 | Native Backend State 由 IO Loop 协调 |
| IBE09 | Logical Read 可以包含多个 Backend Request |
| IBE10 | 执行进度与取消请求分别表达 |
| IBE11 | Native File Record 由 Backend 管理 |
| IBE12 | 在途读取结束前不得关闭对应 FD |
| IBE13 | FD 数值不作为稳定文件身份 |
| IBE14 | 区分 Logical Cancellation 与 Physical Cancellation |
| IBE15 | 底层无法取消时继续保活 Request 和 Buffer |
| IBE16 | Backend Callback 不默认执行任意用户协程 |
| IBE17 | Completion Delivery 复用 Caors |
| IBE18 | IO Loop 不作为通用计算 Executor |
| IBE19 | 分别限制 Pending、In-flight、Buffer 和 Open File |
| IBE20 | 允许等待中的请求只保存轻量 Metadata |
| IBE21 | 不阻塞 Worker 等待 IO Slot |
| IBE22 | Web 使用浏览器异步设施，不强制独立 IO Thread |
| IBE23 | HTTP Range 必须验证响应语义 |
| IBE24 | 不隐式进行无界完整下载以模拟随机访问 |
| IBE25 | Web 完整读取必须具有实际可执行的接收上限 |
| IBE26 | Memory Backend 不经过 Native IO Loop |
| IBE27 | Memory Read 可以直接返回拥有型 Slice |
| IBE28 | 异步读取允许同步完成 |
| IBE29 | Native Shutdown 必须 Drain Request 及 Close Callback；Cancel/上层终态不等于 Native Callback 静默，保留必要 Loop、Completion、File/Provider Lease 至安全条件 |
| IBE30 | Caors 执行设施覆盖 IO 完成及清理寿命 |
| IBE31 | 残留 File Handle 不阻止 IO Runtime 关闭 |

验收：并发提交与 wakeup 合并、提交失败、短读、取消竞争、FD 复用、关闭残留 Handle、队列及预算限制、HTTP 206/200/416、响应体上限、Memory 同步完成、loop 关闭及回调排空。尚未源码审计、编译或压力测试。IO 基础设计冻结，VFS 详细设计下一轮讨论。

## Caors Buffer 接入（CI04–11、CI17–18）

现有 freeze 保持保守语义；首版允许复制并计入峰值。受控 writer 与 budgeted backing 为上游待实现能力，不假定已存在。实际 backend 完成前保留写入内存；共享切片共同保活 reservation，最后分配释放后归还额度。

## Caors Async 接入（CAE05–09、18–20）

复用 completion_source/shared_operation；实际 backend 完成前保留 producer 和资源；waiter cancel 不停止 producer；不在 IO loop 直接恢复业务协程。

## CAE41–43 预算等待

不使用循环 yield；reservation 唯一所有权；CAI06/23 联合研究，首版可采用非阻塞拒绝及领域背压。

## GIO01–10（已确认，IO/VFS 重建修订）

- GIO01：IO 与 VFS 独立逻辑领域，按新架构重新实现，不拆取旧 File Service 代码。
- GIO02：通用完成与交付直接复用 Caors。
- GIO03：物理内存预算随 backing 实际寿命。
- GIO04（修订）：Native、Web、Memory IO 及 VFS 全部从新契约实现，不参考或复用旧状态机、接口、算法及测试实现；以实际锁定依赖 API 和新契约为依据。
- GIO05：严格 HTTP Range 验证，禁止隐式整包回退。
- GIO06：旧 Loose Registry 仅迁移或重新 Cook。
- GIO07：Asset Storage 按新设计实现 manifest/size/hash 验证链，不参考旧实现。
- GIO08（PRC 修订）：新 Sidecar 使用新身份模型；旧测试资产可重新生成 GUID，保留数据按需一次性映射并验证引用。
- GIO09：Sidecar 不覆盖发布，核验平台实现。
- GIO10：按新契约独立编写 Memory/Native/Web IO/VFS 验收；仅按需验证一次性数据转换。
