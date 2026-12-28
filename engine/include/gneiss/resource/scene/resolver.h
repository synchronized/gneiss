// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/data/patch.h>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/resource/scene/graph.h>
#include <set>

namespace gneiss::scene {
struct hierarchy_attachment {
  std::optional<object_address> parent;
  std::uint32_t order{};
};
/// 身份序列操作保留元素和锚点 GUID，回放时才确定位置。删除缺失元素视为已满足。
struct insert_element {
  caors::sequence_element element;
  caors::sequence_anchor anchor;
};
struct remove_element {
  guid identity;
};
struct move_element {
  guid identity;
  caors::sequence_anchor anchor;
};
/// 值替换指向目标值，结构操作指向身份序列本身。操作自持有数据，结构操作按覆盖 ID 撤销。
struct property_override {
  guid component;
  caors::value_path path;
  std::variant<caors::value, insert_element, remove_element, move_element> action;
  // 持久化时必填。用于在尚未展开 Base 时迁移覆盖路径。
  caors::stable_type_id type{};
};
struct bind_reference {
  guid slot;
  component_address target;
  reference_origin origin{reference_origin::local};
  /// 返回绑定值的对象引用副本，不含可选的组件身份。
  [[nodiscard]] object_reference object() const { return {origin, target.object}; }
};
/// 以所属作用域和实例身份定位，不依赖模板当前根对象的 GUID。
struct prefab_instance_address {
  std::vector<guid> instance_path;
  guid instance_id;
};
enum class sibling_position { first, last, before, after };
/// 重挂并按兄弟身份排序。仅 before、after 要求同父且不同于自身的锚点。
struct move_object {
  std::optional<object_address> parent{};
  sibling_position position{sibling_position::last};
  std::variant<std::monostate, object_address, prefab_instance_address> anchor{};
};
/// 新对象身份由操作 target 提供，组件和引用通过后续依赖操作添加。
struct add_object {
  std::string name;
  bool enabled{true};
  move_object placement{};
};
struct add_component {
  component_record component;
};
/// 按对象内组件实例身份删除，仍被引用时拒绝。
struct remove_component {
  guid instance_id;
};
/// 实例操作的 target 由所属作用域路径和实例 GUID 组成，不使用模板根对象 GUID。
struct add_prefab_instance {
  asset::ref<prefab_asset> source;
  move_object placement{};
};
struct move_prefab_instance {
  move_object placement;
};
struct remove_prefab_instance {};
struct remove_subtree {};
struct override_entry {
  guid id;
  object_address target;
  std::variant<property_override, hierarchy_attachment, bind_reference, remove_subtree, add_object,
               move_object, add_component, remove_component, add_prefab_instance,
               move_prefab_instance, remove_prefab_instance>
      action;
  std::vector<guid> dependencies{};
};
/// 覆盖目标和重挂父边相对于实例。绑定值按 origin 解析，挂接位置属于外层对象图。
struct prefab_instance_record {
  guid instance_id;
  asset::ref<prefab_asset> source;
  hierarchy_attachment placement;
  std::vector<override_entry> overrides{};
};
/// 作者对象图。展开后的 graph 只包含规范地址的对象记录。
struct object_graph {
  graph objects;
  std::vector<prefab_instance_record> prefab_instances{};
  /// 本地、继承和跨实例操作使用文档地址。操作 ID 在本图内唯一。
  std::vector<override_entry> overrides{};
  /// 默认按实例声明顺序执行各自的覆盖，最后执行文档操作。
  /// 需要交错时列出全部操作 ID，各持有者内部顺序保持不变。
  std::vector<guid> override_order{};
};
struct prefab_document {
  asset::ref<prefab_asset> base;
  object_graph contents;
};
using prefab_library = std::map<guid, prefab_document>;
enum class conflict {
  missing,
  cycle,
  limit,
  identity,
  hierarchy,
  reference,
  property,
  dependency,
  anchor_missing,
  invalid_anchor,
  component_duplicate,
  root_constraint,
  scope_violation
};
struct diagnostic {
  conflict reason;
  guid source{}, entry{};
};
enum class replay_state { applied, already_satisfied, conflict, dependency_failed };
struct replay_item {
  guid source, entry;
  replay_state state;
  std::optional<conflict> reason{};
  guid dependency{};
  std::vector<guid> instance_path{};
  /// 属性冲突或前置依赖失败时记录请求的逻辑路径。
  std::optional<caors::value_path> failed_path{};
};
using replay_report = std::vector<replay_item>;
// sources 每次重置，记录实际访问的模板 GUID（含 Base、嵌套实例及模板自身），失败时仅含已访问部分。
// report 每次重置。依赖仅指同一文档内在前的操作。
// 调用方提供同一快照内的源文档。失败不修改输入，entry 定位首个冲突操作。
[[nodiscard]] caors::result<scene_asset, diagnostic>
resolve_scene(const object_graph&, const prefab_library&, replay_report* report = nullptr,
              std::set<guid>* sources = nullptr);
[[nodiscard]] caors::result<prefab_asset, diagnostic>
resolve_prefab(asset::ref<prefab_asset>, const prefab_library&, replay_report* report = nullptr,
               std::set<guid>* sources = nullptr);
}
