<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# 逻辑产物与物理包

[目标设计](README.md) · [区间读取与缓冲所有权](io.md) · [虚拟路径、挂载与文件来源](vfs.md) · [导入、身份与构建缓存](asset-pipeline.md)

先验证逻辑产物的身份与布局，再核验物理包索引和内容区间。损坏或截断的输入不能发布为有效内容。

## Artifact / Package AF01–AF19

- AF01 统一 Artifact Container，不统一领域 Payload；逻辑数据可用 Caors Serialization，大块几何/纹理/音频采用领域编码。
- AF02 VFS Package 文件归档与 Asset Package 逻辑资产映射分离，共享 IO。
- AF03 统一 artifact_reader：descriptor/chunks/read_metadata/read_chunk；Loader 不感知物理布局。
- AF04 显式字段宽度、字节序、GUID 编码；禁止直接写 C++ struct。
- AF05 Container/Payload/Schema/Package/Build Identity 分离。
- AF06 Logical Chunk 与 Physical Block 分离；首版一对一，后续允许合并及布局优化。
- AF07 Chunk ID 为 Artifact 局部身份，不默认分配 GUID。
- AF08 Mip/LOD/Audio Block 等领域决定逻辑粒度。
- AF09 存储压缩与领域编码分离，Block 独立压缩，不整包单流压缩。
- AF10 Logical Artifact Identity 与 Physical Blob Hash 分离；重新打包不改变逻辑内容身份，规范化算法待定。
- AF11 SHA-256 内容标识、Package Hash、局部 Checksum 分离；不可信来源需可信加密摘要/必要签名，CRC 不提供真实性。
- AF12 Package Index 随机定位，Web 可少量 Range 获取索引。
- AF13 Manifest/Package 不可变发布，固定构建视图保活对应物理产物。
- AF14 Registry 决定资产覆盖与删除，旧 Package 不隐式回退；VFS Mount 优先级只处理文件。
- AF15 HTTP 206 验证范围；200 按预算完整缓存或拒绝；416 检查版本；禁止混合不同 ETag/版本数据。
- AF16 对齐与 Zero-copy 按能力启用，磁盘和内存对齐独立，验证对象生命周期、字节序及 Backing 所有权。
- AF17 Artifact GC 以当前/固定 Manifest、活动导入、保留构建及 Storage Lease 为根；保护未来 Streaming 读取。
- AF18 Reader 验证 magic/version、范围、溢出、数量、解压大小、预算、codec、hash、映射及类型；未知必需 feature 拒绝。
- AF19 Loose Artifact 优先，随后简单 Package/HTTP Range，最后高级布局优化。

候选格式：Header(magic,container_version,header_size,asset_id,asset_type,payload_format,payload_version,flags,metadata/dependency/chunk offsets and sizes,file_size)；逻辑 Chunk(id,semantic,index,decoded_size,flags)，物理 Block(offset,stored_size,decoded_size,alignment,codec,checksum)。Package 包含 Header、Descriptor Table、Chunk Mapping、Block Table、Data Region。Manifest 固定 Registry、Package URI/size/hash 与 Target Profile。字段布局、codec 与 hash 规范未冻结。

## LAF 契约

| ID | 契约 |
|---|---|
| LAF01 | Artifact 不直接保存 Runtime 对象内存布局 |
| LAF02 | 统一 Artifact Container，不统一领域 Payload |
| LAF03 | Logical Artifact 与 Physical Representation 分离 |
| LAF04 | Logical Artifact Hash 与 Physical Blob Hash 分离 |
| LAF05 | 物理重新打包不改变相同逻辑内容身份 |
| LAF06 | Logical Hash 不包含物理 Offset、Padding 和存储压缩策略 |
| LAF07 | Artifact Descriptor 与磁盘 Header 分离 |
| LAF08 | 首版保留 Artifact Header 中的 Asset GUID |
| LAF09 | Asset Registry 决定资产有效身份及当前版本 |
| LAF10 | Header、Metadata 和索引优先集中在文件前部 |
| LAF11 | Metadata 描述逻辑数据，Chunk 保存领域 Payload |
| LAF12 | 支持反射序列化及专用领域编码 |
| LAF13 | 不强制 Metadata 转换为通用 Value Tree |
| LAF14 | Chunk 粒度由资产领域决定 |
| LAF15 | Chunk ID 使用 Artifact 局部整数身份 |
| LAF16 | Chunk ID 不强制跨 Artifact Revision 稳定 |
| LAF17 | Chunk Semantic 由领域 Schema 定义 |
| LAF18 | chunk_ref 表达解压后 Logical Chunk 内部范围 |
| LAF19 | Chunk Slice 复用拥有型 Shared Buffer |
| LAF20 | Logical Chunk 与 Physical Block 分离 |
| LAF21 | 首版优先使用 Chunk 与 Block 一对一映射 |
| LAF22 | Storage Compression 与 Domain Encoding 分离 |
| LAF23 | Artifact Reader 返回解除通用存储压缩后的逻辑数据 |
| LAF24 | Loose、Packed、Memory 共享 Artifact Reader 契约 |
| LAF25 | Loader 不直接依赖物理 Offset 和 Package 布局 |
| LAF26 | 首版不强制提供 Chunk 内部 Range Read |
| LAF27 | Streamable Version 保活未来读取所需的 Artifact Storage |
| LAF28 | 非 Streamable Version 不强制保活无用 Reader |
| LAF29 | Compiler 通过 Artifact Builder 构建逻辑产物 |
| LAF30 | Artifact Builder 与物理 Writer 职责分离 |
| LAF31 | 不强制完整 Artifact 同时驻留内存 |
| LAF32 | 未完成的 Artifact 不进入正式 CAS 索引 |
| LAF33 | 通用容器采用显式 Little-endian 编码 |
| LAF34 | 禁止直接将 C++ Struct 作为磁盘 ABI |
| LAF35 | File Alignment 与 Memory Alignment 分离 |
| LAF36 | Zero-copy 仅在完整合法性条件满足时启用 |
| LAF37 | Physical Hash、Logical Hash 和局部完整性验证分离 |
| LAF38 | CRC 不作为数据真实性保证 |
| LAF39 | Reader 验证通用结构，Loader 验证领域约束 |
| LAF40 | 解压前验证输出上限及内存预算 |
| LAF41 | Container、Schema、Encoding、Package Version 分离 |
| LAF42 | 未知 Required Feature 必须拒绝 |
| LAF43 | 首版不实现通用 Cooked Artifact Runtime Migration；不兼容派生 Artifact 重新 Cook，作者 Schema 演进由 Editor/Cooker 处理（GC-A08） |
| LAF44 | Loose Artifact 优先于高级 Package 实现 |

## 逻辑身份与布局

Asset GUID、Compile Key、Logical Artifact Hash、Physical Blob Hash、Chunk ID、Block ID 分离。CAS 使用物理字节 SHA-256；逻辑身份以规范化逻辑版本、类型、Schema、Metadata、依赖、逻辑 Chunk 描述及逻辑字节摘要计算，不包含物理位置、压缩及 padding。Variant 与 Asset GUID 是否纳入逻辑摘要的精确规范仍待冻结；打开时必须验证预期身份与类型。

Loose 布局：Fixed Header / Metadata / Dependency Table / Chunk Table / Padding / Payload。Header 候选字段：magic、container_version、header_size、required/optional features、asset_id、asset_type、cooked_schema_version、各表 offset/count/size、file_size。明确宽度及 GUID 编码，little-endian；不直接写 struct。未知 optional feature 仅在可安全跳过且有明确边界时忽略。

## Reader / Builder API 草案

```cpp
using chunk_id = uint32_t;
struct chunk_ref { chunk_id chunk; uint64_t offset; uint64_t size; };
class artifact_reader {
public:
    virtual ~artifact_reader() = default;
    virtual const artifact_descriptor& descriptor() const noexcept = 0;
    virtual std::span<const chunk_descriptor> chunks() const noexcept = 0;
    virtual task<io_result<shared_byte_buffer>> read_metadata_async() const = 0;
    virtual task<io_result<shared_byte_buffer>> read_chunk_async(chunk_id) const = 0;
};
class artifact_builder {
public:
    result<void> set_metadata(shared_byte_buffer);
    result<void> add_dependency(asset_dependency);
    result<chunk_id> add_chunk(chunk_input);
    result<artifact_candidate> finalize();
};
```

签名为概念草案；借用 descriptor/span 受 Reader 寿命约束，异步操作须保活数据源。Chunk descriptor 包含局部 ID、领域 semantic/index、逻辑长度及摘要；物理映射独立。chunk_ref 在解除通用压缩后的字节上取范围，拥有型 Slice 不复制且保活 backing。BC7/ASTC/Opus 等领域编码不由 Reader 解除。None 首版，LZ4/Zstd 按需；不冻结 codec 编号。

Compiler → Builder → Candidate → Writer → CAS → Build Record。允许有界内存或拥有型临时文件来源；未来流式写入。不要求独立类数量。Streamable Version 保活固定 Artifact 来源；旧版本不可访问时不得读取新版本冒充。非流式资产按实际依赖保活。

## 验证与实施

检查 magic/version/feature、offset/count/size/overflow/overlap、codec、解压长度与预算、摘要、局部 ID 与引用；领域 Loader 验证领域数据。局部读取需要可信索引及独立摘要，整包 hash 不能验证单个 range；CRC 非真实性保证。文件对齐与内存对齐独立，typed view 必须满足 C++ 对象寿命、别名、布局、字节序、对齐和保活。优先复用 Caors 已有编码能力（待验证）。不支持的 cooked schema 由 Cooker 重建。先验证 Physics Material 与 Texture Loose 纵向流程，再实现 Package。精确 ABI、规范化 Hash、Codec、Caors API、fuzz 与性能测试待完成。

## PPF 契约

| ID | 契约 |
|---|---|
| PPF01 | Bundle、Package、Manifest、Registry 职责分离 |
| PPF02 | Package 是存储单位，不是资产驻留单位 |
| PPF03 | 首版一个 Bundle 对应一个 Package |
| PPF04 | 单个 Artifact Variant 首版不跨 Package |
| PPF05 | Asset Package 不强制保留完整 Loose 文件字节 |
| PPF06 | Package 索引优先集中在文件前部 |
| PPF07 | Package Entry ID 仅在当前 Package 内有效 |
| PPF08 | Registry Locator 直接定位 Package Entry |
| PPF09 | Package Entry 保留资产身份及类型验证信息 |
| PPF10 | 首版不强制建立 Package GUID Lookup Map |
| PPF11 | Logical Chunk 与 Physical Block 独立 |
| PPF12 | 首版使用 Chunk / Block 一对一映射 |
| PPF13 | 后续允许多个 Chunk 共享或聚合至 Block |
| PPF14 | 首版不支持单 Chunk 跨多个 Block |
| PPF15 | Physical Block 使用 Package 局部整数身份 |
| PPF16 | Block Size 属于打包策略，不是固定格式限制 |
| PPF17 | 禁止使用整包单流压缩破坏随机访问 |
| PPF18 | Physical Block 独立压缩 |
| PPF19 | Compiler 可以提供 Storage Hint |
| PPF20 | 最终物理压缩策略由 Writer / Packager 决定 |
| PPF21 | 物理去重不合并逻辑资产身份 |
| PPF22 | 高级去重及跨包共享延后 |
| PPF23 | Package Reader 与 Artifact Reader 分离 |
| PPF24 | 多个 Artifact Reader 可以共享 Package Reader |
| PPF25 | 首版由 Asset Storage 管理 Package Reader |
| PPF26 | Package Open 支持 Single-flight |
| PPF27 | Package Open Key 使用不可变物理身份及兼容访问上下文 |
| PPF28 | Package Block 首版只进行必要的短期共享 |
| PPF29 | Logical Chunk Cache 作为主要 Streaming CPU Cache |
| PPF30 | Package Reader 负责逻辑到物理范围映射 |
| PPF31 | IO Backend 负责实际 Range 请求优化 |
| PPF32 | 局部读取需要可信索引及独立完整性验证 |
| PPF33 | 首版不实现 Merkle Tree |
| PPF34 | Bootstrap 不依赖尚未初始化的 Asset Registry |
| PPF35 | Manifest 作为构建根 |
| PPF36 | Package 按需打开，不强制启动时全部加载 |
| PPF37 | Patch / DLC 覆盖由 Asset Registry 决定 |
| PPF38 | 首版允许构建完整新 Registry Snapshot 替代 Runtime Overlay |
| PPF39 | 删除及损坏不得隐式回退旧 Artifact |
| PPF40 | Package 发布后保持不可变 |
| PPF41 | 旧 Manifest 和 Storage Lease 保活旧 Package；固定 Session 不得读取新版本冒充旧版本，缺失明确失败 |
| PPF42 | 先发布不可变 CAS/Package，再发布 Registry 和 Manifest，验证完整依赖闭包及声明的持久化保证后切换最终 Active Build Reference（可由 Manifest 本身承担）；远程部署不假设跨文件原子可见，固定版本缺失时明确重试或失败，不混合 Build |
| PPF43 | Packager 不修改 Logical Artifact Identity |
| PPF44 | 高级物理布局不阻塞基础 Streaming 实现 |

## Physical Package 详细设计

Bundle 为 Cooker 逻辑分组，不引入强制 Bundle Handle。Open Package、Load Asset、Preload Bundle、Download Package 与释放存储分别表达。VFS Package 保留文件归档语义，Asset Package 使用 Chunk-aware 布局，按需共享底层容器设施。

布局：Header / Artifact Entry Table / Artifact Descriptors / Chunk Mapping Table / Physical Block Table / Optional String Table / Data Region。Header 候选字段为 magic、version、header_size、required_features、file_size、index_offset/size、artifact_count、block_count、data_offset。索引有界且集中，验证全部范围、计数、溢出、引用及完整性。精确 ABI 待定。

```cpp
using package_entry_id = uint32_t;
using block_id = uint32_t;
struct package_entry {
    caors::guid asset_id, asset_type;
    logical_artifact_hash artifact_hash;
    uint32_t descriptor_index, first_chunk_mapping, chunk_mapping_count;
    // Variant identity.
};
struct chunk_mapping { chunk_id chunk; block_id block; };
struct block_descriptor {
    uint64_t file_offset, stored_size, decoded_size;
    storage_codec codec;
    uint32_t alignment;
    // Integrity information.
};
class package_reader {
public:
    const package_index& index() const noexcept;
    task<io_result<shared_byte_buffer>> read_block_async(block_id) const;
};
```

Registry Locator 的 package_index/entry_index 仅在固定 Manifest 上下文有效；验证 GUID、类型、Variant、逻辑身份。未来 mapping 可增加 decoded_offset/size；首版 offset=0 且完整 Block 对应单 Chunk。大 Chunk 优先由领域 Compiler 合理拆分。64–256 KiB 小块聚合、256 KiB–1 MiB 大块仅为调参方向，非 ABI 限制。独立压缩，Compiler 提供 already_encoded/prefer_uncompressed/preferred_alignment 等提示；物理去重不改变资产身份。

Asset Storage 管理共享 Package Reader（拥有 file_handle 与不可变验证索引）；Packed Artifact Reader 持有 Package Reader 和 Entry ID。Package Open 以物理 hash 与兼容访问上下文为 key，复用 Caors Shared Completion；等待取消不等于 Producer 停止。短期 Block 共享，不建立长期双重缓存。Logical Chunk Cache 主导；Backing 按实际分配计费。Package Reader 映射物理范围，IO Backend 合并 Range；合并需考虑间隙、RTT、带宽、预算与实际并发。

可信 Manifest 提供 Package size、物理 SHA-256、index_sha256；局部读取验证可信索引、Block 完整性和 Logical Chunk 摘要。整包 hash 不足以验证局部范围，摘要本身不证明发布者身份。首版不实现 Merkle Tree。

Bootstrap：Application IO → 基础 VFS Mount → Build Manifest → Registry → AssetManager → Entry Scene。Manifest 候选字段 format_version/build_id/target_profile/entry_scene/registry(uri,size,sha256)/packages(id,uri,size,sha256,index_sha256)。Package 按需打开。

Patch/DLC 由 Registry 显式 Replace/Add/Remove，首版允许 Cooker 生成完整新 Snapshot。不得通过 VFS priority 或损坏回退冒充当前资产。发布不可变 Package → Registry → Manifest → active build reference；旧 Manifest/Storage Lease 保护旧物理对象。远程部署不能假定跨文件原子更新。

Packager 输入 Bundle、Target Profile、Layout/Compression Policy、不可变 Artifact；输出 package_hash/index_hash/package_size/Entry mapping。不得改变逻辑身份、领域编码或分配 Asset GUID。实施：Loose → Simple Package → Remote Range → 压缩/去重/聚合 → 高级布局。具体 ABI、GUID/Variant 逻辑摘要规范、Codec 编号、索引编码、远程信任、Caors API、编译/fuzz/性能验证仍待完成。
