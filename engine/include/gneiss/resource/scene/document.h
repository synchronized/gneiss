// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/serialization/record_migration.h>
#include <gneiss/resource/scene/resolver.h>
#include <memory>
#include <span>

namespace gneiss::scene {
enum class document_kind { scene, prefab };
using manifest = std::map<caors::stable_type_id, caors::serialization::data_schema>;
// 组件逻辑身份与描述记录类型可能不同。每项独立持有完整的历史描述图。
struct author_document {
  document_kind kind{};
  asset::ref<prefab_asset> base{};
  object_graph contents;
  manifest schemas;
};
enum class document_error {
  format,
  version,
  structure,
  schema,
  component,
  revision,
  path,
  removed
};
struct document_issue {
  document_error reason;
  caors::stable_type_id type{};
  guid entry{}, source{};
};
template <class T> using document_result = caors::result<T, document_issue>;
/// 调用方提供同一注册代下的文档快照，键为资产 GUID。成功后整体替换快照，失败不修改输入。
using author_documents = std::map<guid, author_document>;
/// 对象使用文档规范地址，空路径表示整个组件。
struct property_address {
  component_address component;
  caors::value_path path;
};
enum class override_state { inherited, direct, ancestor, partial, local };
struct override_info {
  override_state state{override_state::inherited};
  /// 最近的完整祖先覆盖。存在时须先在该路径处理覆盖。
  std::optional<caors::value_path> owner_path{};
  bool has_conflict{};
};
enum class revert_scope { exact, subtree };
/// 一次回放生成的只读快照，独立持有候选图、诊断和查询索引。源文档变化后显式重新合成。
/// 可并发只读，移动或销毁前须结束所有读取。移出后仅可重新赋值或销毁。
class override_resolution {
  struct index;
  std::unique_ptr<index> index_;
  explicit override_resolution(std::unique_ptr<index>);
  friend caors::result<override_resolution, diagnostic> resolve_overrides(const author_documents&,
                                                                          guid);
  friend caors::result<author_documents, diagnostic> revert_property(const author_documents&, guid,
                                                                     const property_address&,
                                                                     revert_scope,
                                                                     const reflection_generation&);

public:
  override_resolution(override_resolution&&) noexcept;
  override_resolution& operator=(override_resolution&&) noexcept;
  ~override_resolution();
  /// 借用至快照销毁或移动。存在冲突时仅供检查，不能代替正式合成。
  [[nodiscard]] const graph& objects() const&;
  /// 包含来源层与当前层的回放记录，借用期同 objects()。
  [[nodiscard]] std::span<const replay_item> diagnostics() const&;
  [[nodiscard]] bool has_conflicts() const;
  /// 按当前文档规范地址查询，返回值独立持有路径。只读查询不重放覆盖。
  [[nodiscard]] caors::result<override_info, diagnostic> query(const property_address&) const;
};
/// 当前层普通冲突保留在快照中。来源合成失败、结构错误或预算耗尽时不返回快照。
[[nodiscard]] caors::result<override_resolution, diagnostic>
resolve_overrides(const author_documents&, guid owner);
/// 单次查询的便捷入口。批量查询请复用 resolve_overrides 的结果。
[[nodiscard]] caors::result<override_info, diagnostic>
query_override(const author_documents&, guid owner, const property_address&);
/// 仅解除属性替换。祖先完整覆盖、外部依赖或候选验证失败时保留原快照。
[[nodiscard]] caors::result<author_documents, diagnostic>
revert_property(const author_documents&, guid owner, const property_address&, revert_scope,
                const reflection_generation&);
/// 按操作 ID 原子撤销。存在集合外的依赖者时拒绝，不隐式级联。
[[nodiscard]] caors::result<author_documents, diagnostic>
revert_overrides(const author_documents&, guid owner, std::span<const guid> entries,
                 const reflection_generation&);
/// 将单项属性覆盖移动到显式指定的来源模板或其 Base，验证所有提供的文档，不写磁盘。
[[nodiscard]] caors::result<author_documents, diagnostic>
apply_property_override(const author_documents&, guid owner, guid entry, guid destination,
                        const reflection_generation&);
struct scene_link {
  object_address from;
  guid slot;
  component_address target;
};
struct component_reference {
  component_address from;
  caors::serialization::reference_occurrence occurrence;
};
struct reference_scan {
  std::vector<scene_link> links;
  std::vector<component_reference> components;
};
/// 扫描展开图的显式链接和注册描述中的领域引用，不加载资产。
/// 返回值拥有地址和路径，领域类型 ID 仅在当前 runtime 有效。无效图或扫描失败不返回部分结果。
[[nodiscard]] std::optional<reference_scan> scan_references(const graph&,
                                                            const reflection_generation&);
struct schema_component_reference {
  component_address from;
  caors::serialization::schema_reference_occurrence occurrence;
};
/// 用可信目标描述扫描展开图中的组件引用，校验显式链接。返回自有稳定声明与路径。
/// 同步借用输入，缺少描述、遇到不透明数据或图无效时整体失败。发布仍须原生加载校验。
[[nodiscard]] std::optional<std::vector<schema_component_reference>>
scan_component_references(const graph&, const manifest& target_schemas);
/// 离线校验展开后的场景或模板。同步借用输入，仅未注册组件使用可信项目描述。
/// 保留原生变换、组件及链接检查，失败不产生运行时对象。
[[nodiscard]] bool validate_cook_graph(const caors::value&, document_kind,
                                       const reflection_generation&, const manifest& project);
enum class address_role { parent, link, target, anchor, instance_target, instance_anchor };
/// 作者文档中的显式地址。声明者为本地对象或实例，文档级操作的声明者为空。
struct author_reference {
  guid declaration{}, entry{};
  address_role role{};
  object_address address;
  guid slot{}, component{};
  reference_origin origin{reference_origin::local};
};
/// 仅扫描结构化地址，不解析模板、不加载资产。实例地址末尾 GUID 代表实例。
[[nodiscard]] std::vector<author_reference> scan_author_references(const author_document&);
struct instance_edit {
  author_documents documents;
  std::map<object_address, object_address> remap;
  /// 调用方提供的上层文档中，按每个放置点展开的对象地址变化。
  std::map<guid, std::map<object_address, object_address>> dependent_remaps{};
};
/// 复制直接声明的实例及所属覆盖，copy 由调用方分配。输入不变。
[[nodiscard]] caors::result<instance_edit, diagnostic>
duplicate_instance(const author_documents&, guid owner, guid instance, guid copy,
                   const reflection_generation&);
enum class unpack_mode { recursive, keep_nested };
/// 解除直接声明的实例，按选项保留嵌套模板来源。失败不交付部分结果。
[[nodiscard]] caors::result<instance_edit, diagnostic>
unpack_instance(const author_documents&, guid owner, guid instance, const reflection_generation&,
                unpack_mode mode = unpack_mode::recursive);
/// 将本地对象子树提取到新模板，在原文档中以指定实例替换。只返回内存快照。
[[nodiscard]] caors::result<instance_edit, diagnostic> extract_prefab(const author_documents&,
                                                                      guid owner, guid root,
                                                                      guid asset_id, guid instance,
                                                                      const reflection_generation&);
struct migration_route {
  std::vector<caors::serialization::data_schema> intermediate{};
  std::vector<caors::serialization::record_revision> revisions{};
};
using migration_routes = std::map<caors::stable_type_id, migration_route>;

// 输入值由调用方保留。解析不查询原生注册代，不展开实例或触发资产加载。
[[nodiscard]] document_result<caors::value> encode(const author_document&);
[[nodiscard]] document_result<author_document> read_document(const caors::value&);
[[nodiscard]] document_result<author_document> capture_document(document_kind, object_graph,
                                                                const reflection_generation&,
                                                                asset::ref<prefab_asset> base = {});
/// 在副本上前向迁移，先验证历史快照，再同步升级组件数据与指向继承组件的覆盖路径。
/// 同步借用注册代和可选的可信项目描述，项目描述仅补充未注册类型。
[[nodiscard]] document_result<author_document> migrate_document(const author_document&,
                                                                const reflection_generation&,
                                                                const migration_routes& routes = {},
                                                                const manifest& project = {});
/// 以独立的目标描述 Schema 迁移作者数据。调用方须提供同批、可信的组件类型映射与迁移规则。
/// 不加载原生组件，也不验证运行时实例化能力。缺少目标类型或规则时保留原文档并返回错误。
[[nodiscard]] document_result<author_document>
migrate_document(const author_document&, const manifest& target_schemas,
                 const migration_routes& routes = {});
// 整批模板统一到同一个注册代。任一文档失败时，不交付部分升级的模板库。
[[nodiscard]] document_result<prefab_library>
migrate_library(const std::map<guid, author_document>&, const reflection_generation&,
                const migration_routes& routes = {});
}
