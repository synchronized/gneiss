---
document_id: refactoring-roadmap
title: 核心重构路线与验收计划
version: '0.01'
status: draft
kind: design
updated: '2026-11-28'
supersedes: null
dependencies: [core-refactoring, meta-refactoring, serialization-refactoring, memory, container]
related: [project]
---
# 核心重构路线与验收计划

| 阶段 | 范围 | 验收 |
|---|---|---|
| P0 | 当前 commit、构建、测试、API 差异 | refactoring-baseline.md，源码位置与风险 |
| P1 | Backend、Tag、Resource、Allocator | 对齐、溢出、跨线程 free、bootstrap、嵌套构造、等价与传播 |
| P2 | STL 容器、String Name、Hash、身份 | 并发 Intern、无分配 find、异构查询、跨模块身份 |
| P3 | Storage、Owned Object、Arena | SBO/Heap、不可移动、异常清理、多继承、marker/reset |
| P4 | Native Descriptor、Registry/Freeze | 多 Registry、未注册 fallback、冲突、失败保留 Builder |
| P5 | Any/Any Ref/Value Ref | 权限、借用、不可移动 Any、清理不访问 Registry、消费语义 |
| P6 | Capability 与 Meta Path | scalar/enum；sequence/identity；map/set；optional/variant；owner；representation/reference；path |
| P7 | Core Value/Path/Patch/Diff | 13 kinds、确定性、不可变、逆 Patch、临时内存隔离 |
| P8 | Contract/Plan | 授权、歧义、递归、Nullability、稳定 tag、操作路径 |
| P9 | Capture、Restore Into、Construct、Replace、Scan/Remap、Path、格式 | 失败语义、缺失字段、引用不解析、直接格式路径可选 |
| P10 | 迁移、集成、Benchmark | 删除临时兼容层、跨平台验证 |

P7 可在 P3 后与 Meta 并行；P8 依赖 P6/P7。每阶段独立编译测试。P0 不重构；先核实源码再决定复用或删除。任务包含 ID、模块、设计 ID、依赖、范围、非目标、测试、验收。

测试：Unit/Integration/Fault Injection/Benchmark 分离。覆盖 Freeze/Commit 分配失败、不可移动 Metadata、Any Clone 异常、Setter 失败、嵌套写回、部分 Restore、Replace 候选失败、Patch 原值不变、Arena 回收、Registry 清理、不同 Resource 移动。随机属性测试 apply_patch(a,diff(a,b))==b 与 inverse 恢复。Windows MSVC、Linux GCC/Clang、macOS ARM64、Emscripten；适用 ASan/UBSan/TSan，Wasm 异常配置单独验证。

迁移：instance/basic_instance/const_instance/make_instance → any_ref/basic_any_ref/const_any_ref/make_any_ref；移除 Handle 隐式 Registry 强引用、Any 借用模式、统一移动限制、Property 平行读写、旧 property_path、独立 Tagged Allocator 提案、通用引用解析器。仅实际存在接口才迁移。

非目标：自研通用堆、Vector/String、默认 Flat Hash 替换、Fixed/Object Pool 非必要实现、lock-free pool、JIT、热卸载、通用事务、HAMT、生命周期 token。性能指标先测量，不锁定 sizeof。
