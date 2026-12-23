// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "graph_codec.h"
#include <algorithm>
#include <set>

namespace gneiss::scene {
namespace {
using edit_result = caors::result<author_documents, diagnostic>;
auto fail(conflict reason, guid source, guid entry = {}) {
  return caors::unexpected{diagnostic{reason, source, entry}};
}
std::optional<diagnostic> erase_entries(object_graph& graph, guid owner,
                                        std::span<const guid> entries) {
  std::set<guid> ids;
  if (entries.empty())
    return diagnostic{conflict::missing, owner};
  for (auto id : entries)
    if (!id || !ids.insert(id).second)
      return diagnostic{conflict::identity, owner, id};
  auto missing = ids;
  for (auto& op : detail::all_overrides(graph)) {
    if (ids.contains(op.id)) {
      if (!missing.erase(op.id))
        return diagnostic{conflict::identity, owner, op.id};
    } else {
      for (auto dep : op.dependencies)
        if (ids.contains(dep))
          return diagnostic{conflict::dependency, owner, op.id};
    }
  }
  if (!missing.empty())
    return diagnostic{conflict::missing, owner, *missing.begin()};
  auto remove = [&](auto& op) { return ids.contains(op.id); };
  for (auto& instance : graph.prefab_instances)
    std::erase_if(instance.overrides, remove);
  std::erase_if(graph.overrides, remove);
  std::erase_if(graph.override_order, [&](auto id) { return ids.contains(id); });
  return {};
}
// 只对候选文档操作。所有来源统一检查后才返回可整体替换的快照。
std::optional<diagnostic> validate_snapshot(const author_documents& docs,
                                            const reflection_generation& generation, guid owner,
                                            const override_entry* expected = nullptr) {
  prefab_library library;
  for (auto& [id, doc] : docs) {
    if (!id)
      return diagnostic{conflict::identity, id};
    auto encoded = encode(doc);
    if (!encoded)
      return diagnostic{conflict::property, id, encoded.error().entry};
    auto checked = migrate_document(doc, generation);
    if (!checked)
      return diagnostic{conflict::property, id, checked.error().entry};
    if (doc.kind == document_kind::prefab)
      library.emplace(id, prefab_document{doc.base, doc.contents});
  }
  for (auto& [id, doc] : docs) {
    graph nodes;
    if (doc.kind == document_kind::scene) {
      auto scene = resolve_scene(doc.contents, library);
      if (!scene) {
        auto issue = scene.error();
        if (!issue.source)
          issue.source = id;
        return issue;
      }
      nodes = std::move(scene->objects);
    } else {
      auto prefab = resolve_prefab(asset::ref<prefab_asset>{id}, library);
      if (!prefab)
        return prefab.error();
      nodes = std::move(prefab->objects);
    }
    if (!expected || id != owner)
      continue;
    // 中间 Variant 或后续覆盖可能遮蔽目标值，不能以“合成成功”代替验证。
    auto& patch = std::get<property_override>(expected->action);
    auto node = std::ranges::find(nodes, expected->target, &object_record::address);
    if (node == nodes.end())
      return diagnostic{conflict::missing, id, expected->id};
    auto part =
        std::ranges::find(node->components, patch.component, &component_record::instance_id);
    if (part == node->components.end() || part->type != patch.type)
      return diagnostic{conflict::missing, id, expected->id};
    const caors::patch_operation operation{patch.path, caors::replace_value{patch.replacement}};
    auto value = caors::apply_patch(part->data, std::span{&operation, 1});
    if (!value || *value != part->data)
      return diagnostic{conflict::property, id, expected->id};
  }
  return {};
}
}
edit_result revert_overrides(const author_documents& docs, guid owner,
                             std::span<const guid> entries,
                             const reflection_generation& generation) {
  if (!docs.contains(owner))
    return fail(conflict::missing, owner);
  auto candidate = docs;
  if (auto issue = erase_entries(candidate.at(owner).contents, owner, entries))
    return caors::unexpected{*issue};
  if (auto issue = validate_snapshot(candidate, generation, owner))
    return caors::unexpected{*issue};
  return candidate;
}
edit_result apply_property_override(const author_documents& docs, guid owner, guid entry,
                                    guid destination, const reflection_generation& generation) {
  if (!docs.contains(owner) || !docs.contains(destination))
    return fail(conflict::missing, owner, entry);
  if (!destination || owner == destination || docs.at(destination).kind != document_kind::prefab)
    return fail(conflict::scope_violation, owner, entry);
  auto& from = docs.at(owner);
  auto ordered = detail::ordered_overrides(from.contents);
  if (!ordered)
    return fail(conflict::dependency, owner, entry);
  auto found = std::ranges::find_if(*ordered, [&](auto& item) { return item.op->id == entry; });
  if (found == ordered->end())
    return fail(conflict::missing, owner, entry);
  auto moved = *found->op;
  auto* patch = std::get_if<property_override>(&moved.action);
  if (!patch)
    return fail(conflict::property, owner, entry);
  // 复合记录和 GUID 可能包含仅属于当前作用域的引用，未扫描前不能移入共享模板。
  switch (patch->replacement.kind()) {
  case caors::value_kind::boolean:
  case caors::value_kind::int64:
  case caors::value_kind::uint64:
  case caors::value_kind::float32:
  case caors::value_kind::float64:
  case caors::value_kind::string:
    break;
  default:
    return fail(conflict::scope_violation, owner, entry);
  }
  if (!moved.dependencies.empty())
    return fail(conflict::dependency, owner, entry);
  auto expected = moved;
  auto& address = expected.target.instance_path;
  if (found->owner)
    address.insert(address.begin(), found->owner);
  // 只允许向直接声明的实例来源或当前文档的 Base 链移动。跨入来源时移除一层路径。
  guid source = from.base.id();
  if (!address.empty()) {
    auto& instances = from.contents.prefab_instances;
    auto instance =
        std::ranges::find(instances, address.front(), &prefab_instance_record::instance_id);
    if (instance != instances.end()) {
      source = instance->source.id();
      moved.target.instance_path.assign(address.begin() + 1, address.end());
    }
  }
  std::set<guid> chain;
  while (source != destination) {
    if (!source || !docs.contains(source) || !chain.insert(source).second)
      return fail(conflict::scope_violation, owner, entry);
    source = docs.at(source).base.id();
  }
  if (auto issue = validate_snapshot(docs, generation, owner, &expected))
    return caors::unexpected{*issue};
  auto candidate = docs;
  if (auto issue = erase_entries(candidate.at(owner).contents, owner, std::span{&entry, 1}))
    return caors::unexpected{*issue};
  auto& target = candidate.at(destination);
  for (auto& op : detail::all_overrides(target.contents))
    if (op.id == entry)
      return fail(conflict::identity, destination, entry);
  target.schemas.try_emplace(patch->type, from.schemas.at(patch->type));
  target.contents.overrides.push_back(std::move(moved));
  if (!target.contents.override_order.empty())
    target.contents.override_order.push_back(entry);
  if (auto issue = validate_snapshot(candidate, generation, owner, &expected))
    return caors::unexpected{*issue};
  return candidate;
}
}
