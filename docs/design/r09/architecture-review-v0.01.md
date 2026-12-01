---
document_id: architecture-review
title: R09 整体架构审查记录
version: '0.01'
status: draft
kind: design
updated: '2026-11-28'
supersedes: null
dependencies: [core-refactoring, meta-refactoring, serialization-refactoring, memory, container]
related: [project]
---
# R09 整体架构审查记录

| 决策 | 状态 | 结论 |
|---|---|---|
| R09-01 | 设计默认 | 分层不变；Ops 和身份独立；Base 初始化无环 |
| R09-02D | 用户确认 B | Any 支持不可移动类型，Heap 直接构造 |
| R09-03 | 设计默认 | readable/writable 独立，按需 intrinsic 验证 |
| R09-03A | 用户确认 | instance → any_ref，工厂同步 |
| R09-04G | 用户确认 C | Construct/Restore Into/Replace 缺失字段语义分离 |
| R09-05 | 设计默认 | 原生操作无通用回滚；逻辑 Patch 与发布边界强保证 |
| R09-06 | 设计默认 | 32 B SBO，布局实测，独立 Benchmark |
| R09-06A | 用户同意方向 | Registry Owner 强引用，Handle 非拥有；三指针 Type、Any 清理独立为设计默认 |
| R09-07 | 用户同意推进 | P0–P10 分阶段实施 |

替代关系：R06-09 公共 Handle 保活被 R09-06A 替代；R07-05B Any/持久化统一移动要求被 R09-02D/04A 替代；R08 Instance 命名被 R09-03A 替代。历史附录仅供追溯。

未决：未登记 intrinsic 诊断接口、String Name 写入授权、C array 适配细节、原生容器 traits 假阳性、别名安装、Schema Migration、格式编码与限制、跨 DSO ABI、性能与布局。不得将审查完成等同源码验证。
