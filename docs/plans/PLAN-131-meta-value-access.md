<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Gneiss contributors -->

# PLAN-131 Meta 原生值与属性位置

## 状态与范围

2026-11-25，本地实施与验收完成，见[验收记录](../records/2026-11-25-plan131-meta-value-access.md)。
范围见 [0.53.0 版本计划](VER-053-0.53.0-meta-access.md)，顺序见
[DEV-053](DEV-053-meta-access.md)。分工见 [ADR-132](../decisions/ADR-132-meta-value-and-location.md)，
原始讨论见[值访问草案](../design/meta-value-access-v1.md)。
本文以现有 [属性访问参考](../reference/reflection.md)为基线。

## 目标与设计边界

- `instance` 只借用可寻址的原生对象。
- `meta::any` 表达原生对象值，支持拥有或显式借用。它复用原生 `type_ops` 管理拥有值，
  并提供只读或可写实例借用。默认可移动，复制实际值通过显式 `clone()`。
- `value_ref` 表达宿主上的一个逻辑位置，负责读取、整值写回与可选直接借用。
  从 getter 取得的拥有值由调用方持有，setter 通过显式调用提交。能力 View 绑定实际对象。
- `read_path/write_path` 为上层路径操作，组合相同的 getter、setter 和权限协议。
  若真实调用点反复持有根对象和路径，再增加转发到同一实现的便利句柄。
- `gneiss::value` 继续表示面向编辑、持久化和交换的数据。SBO、`vector<bool>`、
  共享 `access_mode` 全量迁移及通用事务单独评估。

## 最小完整用例

以 `Top::get_a() const -> A`、`Top::set_a(const A&)`、`A::set_b(int)` 为例。
底层先绑定 `a`，调用 getter 并获得拥有型 `any`，借用其中的 `A` 修改 `b`，最后给
`a` 整体赋值。上层 `write_path(root, {a_id, b_id}, value)` 一次表达同样的操作。
内层拒绝时停止向外提交，外层拒绝时返回原错误。退出时释放值及其借用，然后销毁宿主。

## 实施顺序

1. 实现 `any` 堆存储和 `materialize(const_instance)`。按值 getter 直接构造拥有值，
   对已有对象按原生复制语义构造。先用现有属性代理、`assign()` 与 `write_path()`
   对照验证两层调用。明确 borrowed 模式的权限及生命周期。
2. 实现 `property.bind()` 与最小 `value_ref`，提供 `get/set/try_borrow`。
   将路径读写与实际编辑消费者接到该协议。按值 getter 保活到该层 setter 完成，
   稳定借用按已注册权限直接访问。避免在两套字段对象上分别维护写回规则。
3. 迁移序列化与其余调用点，删除 `instance` 中已无调用者的代理状态。与
   [PLAN-130](PLAN-130-meta-open-capabilities.md) 协调收敛能力 View，退出面向代理的临时接口。
4. 补齐参考文档、定向回归及版本候选验证。评估模板权限迁移、容器代理元素和 SBO 的独立范围。

路径、JSON 编解码、快照、编辑器和运行时属性已使用同一位置协议。属性代理状态已从
`instance` 移除。能力 View 通过实际对象地址调用操作表。SBO、容器代理和权限模板迁移
保留独立评估范围，具体行为见[反射参考](../reference/reflection.md#属性位置)。

`any` 直接保存类型、地址和存储模式。堆拥有、可写借用和只读借用由模式区分，
生命周期操作从类型的原生操作表取得。借用实例仅在调用方请求视图时构造。

## 验收

- 按值 getter 的返回对象可在调用结束后继续反射。移动和析构正确，借用模式不析构宿主。
- 原生对齐正确。不可复制值可由 getter 直接构造，`clone()` 在不支持复制时返回明确错误。
- 底层显式赋值和上层路径赋值得到相同结果。覆盖内、外 setter 拒绝及直接成员。
- 冻结 registry 的数据能随反射值保活。借用失败、类型错误及临时 `any` 获取借用的限制可验证。
- 路径与序列化迁移完成后，确认生产调用不依赖旧代理状态。
