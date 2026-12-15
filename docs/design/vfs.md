<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 虚拟路径、挂载与文件来源

[目标设计](README.md) · [区间读取与缓冲所有权](io.md) · [逻辑产物与物理包](artifact-format.md)

沿虚拟路径查找来源、打开文件，再在读取途中卸载挂载点。检查新查找的可见性和已打开文件的存活条件。

## 契约

| ID | 契约 |
|---|---|
| VFC01 | VFS 是独立逻辑领域，建立在 IO 之上 |
| VFC02 | VFS 命名遵循 CNP，常用类型根命名空间，复杂家族 gneiss::vfs |
| VFC03 | 底层 IO 不强制经过 VFS |
| VFC04 | 引入拥有型规范化 vfs_path |
| VFC05 | VFS Path 不实现完整通用 URI 语义 |
| VFC06 | 保留字符串便利接口 |
| VFC07 | Scheme 使用小写 ASCII，路径使用 UTF-8 |
| VFC08 | VFS 核心严格使用 / 分隔符 |
| VFC09 | 逻辑路径始终区分大小写 |
| VFC10 | Import / Cooker 检测不可移植路径冲突 |
| VFC11 | Scheme 可扩展，不使用固定枚举 |
| VFC12 | 默认 Namespace 由上层配置定义 |
| VFC13 | Mount 使用最长路径段前缀匹配 |
| VFC14 | 相同前缀按 Priority 排序 |
| VFC15 | 拒绝相同规范化前缀及 Priority |
| VFC16 | 仅明确的 Not Found 允许回退 |
| VFC17 | Mount Table 使用不可变 Snapshot |
| VFC18 | Mount 修改由 Control Domain 串行管理 |
| VFC19 | 不持有 Mount Table 锁跨 await |
| VFC20 | Lazy Task 在调用时捕获 URI 和 Snapshot |
| VFC21 | 实际启动时重新验证 VFS Admission |
| VFC22 | Unmount 不破坏已有 Snapshot 和 File Handle |
| VFC23 | 基础接口正式命名 gneiss::vfs::provider（GC-A04，替代历史 file_system / file_provider） |
| VFC24 | Provider 接收拥有型局部相对路径 |
| VFC25 | 首版 Provider 仅要求最小 Open 能力 |
| VFC26 | 首版不强制提供 Exists、Enumeration 和 Watch |
| VFC27 | VFS Core 不负责通用文件内容缓存 |
| VFC28 | VFS 关闭不自动关闭 Application IO Runtime |

## 路径与命名空间

vfs_path 拥有规范化字符串；parse 返回 Result，scheme/path/string 返回借用视图。格式 scheme://path，第一段不是 authority。不解析 query、fragment 或百分号编码；拒绝反斜杠、NUL、越根 ..，合并重复 / 与 .，合法 .. 消去前段。保留路径大小写。I17 的严格物理隔离要求仅适用于未来安全 Provider；普通 Directory Provider 采用可信目录模型，不承诺物理隔离。默认 res、engine、project、cache、user、temp 由上层配置；不默认引入 asset scheme。逻辑大小写与 Native 实际查找行为区别对待，Cooker 检测不可移植冲突。

## Mount 与解析

mount_entry 保存 id、规范化 prefix、priority、shared_ptr&lt;provider&gt;。匹配完整路径段，最长前缀优先，同前缀高 priority 优先，拒绝同前缀同优先级。只有明确 not_found 才继续其他匹配项；权限、损坏、取消、超时等直接返回。Mount Snapshot 包含 revision 与 entries，修改由 Control Domain 串行发布；atomic shared_ptr 或短锁均可，不持锁跨 await。旧快照保活 Provider；卸载不撤销已捕获快照或已打开文件。

## 候选 API（未编译）

```cpp
class provider {
public:
    virtual ~provider() = default;
    virtual task<io_result<file_handle>> open_async(
        provider_path path, std::stop_token cancellation) = 0;
};
class virtual_file_system {
public:
    result<mount_id> mount(vfs_path prefix,
        std::shared_ptr<provider> provider, mount_options options = {});
    result<void> unmount(mount_id id);
    std::vector<mount_info> list_mounts() const;
    task<io_result<file_handle>> open_async(vfs_path path,
        std::stop_token cancellation = {}) const;
    task<io_result<shared_byte_buffer>> read_all_async(vfs_path path,
        std::stop_token cancellation = {}) const;
};
```

字符串便利重载；read_all 为 open + read_all 组合。普通包装函数在调用时捕获拥有路径、Snapshot；实际启动时检查仍有效的 VFS admission，不能借用已销毁 VFS。Provider path 为去除 Mount Prefix 的拥有型相对路径。具体 admission 控制状态及同步实现待验证。使用 Caors 实际 Task/Result 类型，不新增通用包装。

## 生命周期与验收

关闭 VFS 不关闭 Application IO Runtime；未启动任务拒绝接纳，在途任务按取消及 Drain 契约处理。已打开文件遵循独立 File State 寿命。测试路径边界、大小写、越根、错误回退、同级歧义、并发卸载、旧 lazy task、关闭后拒绝、Provider 保活。VFS 不负责资产身份、版本、依赖、缓存或写入事务。Runtime Read VFS 与 Authoring Write 分离；写入明确目标，不按读取优先级选择任意可写 Mount；不强制 Provider 写入能力。Native 路径安全、Provider 并发、Caors API 尚未源码及编译验证。Package 实现仍遵循 AF02/AF19 的分离与分阶段实施原则。

## File Provider 契约

| ID | 契约 |
|---|---|
| FP01 | Provider 保持最小只读 Open 接口 |
| FP02 | Directory Provider 负责合法 Native 路径映射 |
| FP03 | VFS 路径合法不代表 Native 访问合法 |
| FP04 | 未来安全 Provider 不得仅依赖 canonical 保证 Root Containment |
| FP05 | 首版取消 directory_access_policy |
| FP06 | 首版采用可信目录模型，允许系统解析符号链接 |
| FP07 | 普通 Directory Provider 不用于不可信访问 |
| FP08 | Memory Provider 首版采用 Builder + Immutable Map |
| FP09 | Memory File 共享不可变 Buffer |
| FP10 | VFS Package 与 Asset Package 逻辑语义分离 |
| FP11 | VFS Package 不解释 Asset GUID 和 Chunk Semantic |
| FP12 | 允许共享底层 Container / Block Reader 能力 |
| FP13 | 不强制两种 Package 使用相同磁盘格式 |
| FP14 | 不提前建立通用 Container Framework |
| FP15 | 未压缩 Package Entry 使用 Subrange File State |
| FP16 | Package Index 初始化完成并验证后才能发布 |
| FP17 | Package Index 发布后保持不可变 |
| FP18 | HTTP Provider 负责 URL 映射，不负责 Fetch 实现 |
| FP19 | HTTP Provider 对逻辑路径段正确 URL 编码 |
| FP20 | 正式 Web Build 优先使用精确位置或 Manifest |
| FP21 | 已发布 Provider 支持并发 Open |
| FP22 | File State 只保活后续读取需要的状态 |
| FP23 | Unmount 不破坏在途 Open 及已有 File Handle |
| FP24 | 首版不建立全局 Provider Registry |
| FP25 | Provider 扩展不强制依赖 Meta Reflection |
| FP26 | 只有明确 Not Found 允许 Overlay 回退 |
| FP27 | 首版优先完成 Loose Artifact 纵向流程 |
| FP28 | 通用 Package 与高级 Container 能力分阶段实施 |

## Provider 实施细化

Directory：Root 是定位边界而非权限边界。保留 I17 的逻辑路径验证，拒绝绝对路径、NUL、越根及平台危险路径段（如 Windows drive/UNC、设备名及 ADS）；不允许路径拼接重置 Root。允许正常符号链接解析，不声称安全沙箱。此节明确替代 I17 对普通 Provider 的严格物理隔离要求；未来 confined Provider 仍需平台可验证的实际打开策略，不以 canonical 预检查代替。普通 Provider 不接受不可信访问。具体平台规则待验证。

Memory：builder 校验规范化路径和重复项，发布不可变 Map；File State 共享 Buffer，read_at 返回拥有型 Slice。Package：异步 Factory 读取并验证不可变 Index 后 Mount，检查范围、溢出及重复路径；未压缩 Entry 使用保活 Parent 的 Subrange，压缩能力延后。VFS Package 与 Asset Package 分别解释路径和资产/Chunk 索引；共享物理读取、校验、codec 等能力不要求相同磁盘格式。Container API 不冻结。

HTTP：不可变 Base URL 或 Manifest 映射，逐段编码 UTF-8 路径（百分号作为数据编码），Fetch/Range 由 Backend 执行。Origin、Redirect、版本验证及响应限制需明确；不将任意 HTTP 错误映射为 not_found。正式构建优先精确定位。

Provider 并发 Open；旧 Snapshot 与在途 Open 保活 Provider，File State 仅保活实际读取依赖。Unmount 不撤销旧 Handle；Unmount、Provider Drain、Provider Release 分离，Project Shutdown 仍需关闭接纳及 Drain，Provider 必须覆盖实际 File/Operation 寿命或合法移交。自定义 Provider 直接通过 shared_ptr&lt;provider&gt; Mount，不要求全局 Registry 或 Meta。错误映射保留真实失败，仅明确 not_found 回退。

测试逻辑路径、平台危险段、可信符号链接、并发 Open/Unmount、重复 Index、范围溢出、URL 编码、错误回退、关闭与保活。未进行源码、编译、压力测试或完整历史冲突审计。
