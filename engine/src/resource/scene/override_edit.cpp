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
bool same_step(const caors::value_step& a, const caors::value_step& b) {
  return std::visit(
      [&](const auto& step) {
        auto* other = std::get_if<std::decay_t<decltype(step)>>(&b);
        if (!other)
          return false;
        if constexpr (requires { step.name; })
          return step.name == other->name;
        else if constexpr (requires { step.identity; })
          return step.identity == other->identity;
        else if constexpr (requires { step.key; })
          return step.key == other->key;
        else if constexpr (requires { step.tag; })
          return step.tag == other->tag;
        else
          return false;
      },
      a);
}
bool prefix(const caors::value_path& a, const caors::value_path& b) {
  return a.size() <= b.size() && std::equal(a.begin(), a.end(), b.begin(), same_step);
}
object_address document_target(detail::scoped_override item) {
  auto object = item.op->target;
  if (item.owner) {
    object.instance_path.insert(object.instance_path.begin(), item.owner);
  }
  return object;
}
bool affects_element(const property_override& patch, const caors::value_path& path) {
  if (path.size() <= patch.path.size() || !prefix(patch.path, path)) {
    return false;
  }
  auto* step = std::get_if<caors::identity_step>(&path[patch.path.size()]);
  return step && step->identity == detail::element_id(patch);
}
// 移到来源后，沿途各层剩余的写入都会在它之后回放。同值写入也保留覆盖意图。
bool masks_property(const object_graph& graph, const object_address& target,
                    const property_override& patch) {
  auto ordered = detail::ordered_overrides(graph);
  if (!ordered) {
    return true;
  }
  return std::ranges::any_of(*ordered, [&](auto item) {
    auto* other = std::get_if<property_override>(&item.op->action);
    if (!other || other->component != patch.component || document_target(item) != target) {
      return false;
    }
    if (std::holds_alternative<caors::value>(other->action)) {
      return prefix(other->path, patch.path) || prefix(patch.path, other->path);
    }
    // 元素移动和其他身份的增删都不替换当前元素的值。
    return !std::holds_alternative<move_element>(other->action) &&
           affects_element(*other, patch.path);
  });
}
struct property_matches {
  override_info info;
  guid ancestor{};
  std::vector<guid> exact, descendants;
};
// 只匹配当前文档的作者操作。继承层可复用同一操作 ID，不能按裸 ID 合并回放结果。
caors::result<property_matches, diagnostic>
inspect_property(const author_documents& docs, guid owner, const property_address& address) {
  if (!owner || !docs.contains(owner))
    return fail(conflict::missing, owner);
  if (!address.component.component_id || !address.component.object.object_id ||
      address.path.size() > 64 ||
      std::ranges::any_of(
          address.path,
          [](auto& step) { return std::holds_alternative<caors::index_step>(step); }) ||
      !caors::encode_value_path(address.path))
    return fail(conflict::property, owner);
  auto& doc = docs.at(owner);
  auto& objects = doc.contents;
  auto ordered = detail::ordered_overrides(objects);
  if (!ordered)
    return fail(conflict::dependency, owner);
  prefab_library library;
  for (auto& [id, source] : docs)
    if (source.kind == document_kind::prefab)
      library.emplace(id, prefab_document{source.base, source.contents});
  replay_report report;
  auto candidate = detail::inspect_graph(doc, owner, library, report);
  if (!candidate)
    return caors::unexpected{candidate.error()};
  auto& resolved = *candidate;
  auto source = doc.kind == document_kind::scene ? guid{} : owner;
  std::map<guid, replay_state> states;
  for (auto& item : report)
    if (item.source == source && !states.emplace(item.entry, item.state).second)
      return fail(conflict::identity, owner, item.entry);
  property_matches matches;
  bool structural = false;
  bool removed = false;
  auto& info = matches.info;
  auto& target = address.component;
  auto local = std::ranges::any_of(objects.objects, [&](auto& obj) {
    return obj.address == target.object &&
           std::ranges::find(obj.components, target.component_id, &component_record::instance_id) !=
               obj.components.end();
  });
  for (auto item : *ordered) {
    if (document_target(item) != target.object) {
      continue;
    }
    const auto* op = item.op;
    auto state = states.find(op->id);
    if (state == states.end())
      return fail(conflict::missing, owner, op->id);
    bool failed =
        state->second == replay_state::conflict || state->second == replay_state::dependency_failed;
    if (auto* add = std::get_if<add_component>(&op->action);
        add && add->component.instance_id == target.component_id) {
      if (!failed)
        local = true;
      else
        info.has_conflict = true;
    }
    if (auto* remove = std::get_if<remove_component>(&op->action);
        remove && remove->instance_id == target.component_id && failed)
      info.has_conflict = true;
    auto* patch = std::get_if<property_override>(&op->action);
    if (!patch || patch->component != target.component_id)
      continue;
    if (!std::holds_alternative<caors::value>(patch->action)) {
      bool element = affects_element(*patch, address.path);
      if (prefix(address.path, patch->path) || element) {
        structural = true;
        info.has_conflict |= failed;
      }
      if (element && !failed) {
        if (std::holds_alternative<insert_element>(patch->action)) {
          local = true;
          removed = false;
        } else if (std::holds_alternative<remove_element>(patch->action)) {
          removed = address.path.size() == patch->path.size() + 1;
        }
      }
      continue;
    }
    if (prefix(address.path, patch->path)) {
      auto& ids = address.path.size() == patch->path.size() ? matches.exact : matches.descendants;
      ids.push_back(op->id);
    } else if (prefix(patch->path, address.path)) {
      if (!info.owner_path || patch->path.size() >= info.owner_path->size()) {
        info.owner_path = patch->path;
        matches.ancestor = op->id;
      }
    } else
      continue;
    info.has_conflict |= failed;
  }
  if (!info.has_conflict) {
    auto node = std::ranges::find(resolved, target.object, &object_record::address);
    if (node == resolved.end())
      return fail(conflict::missing, owner);
    auto part =
        std::ranges::find(node->components, target.component_id, &component_record::instance_id);
    if (part == node->components.end())
      return fail(conflict::missing, owner);
    if (!removed && !caors::read_path(part->data, address.path))
      return fail(conflict::property, owner);
  }
  if (removed) {
    info.state = override_state::partial;
    return matches;
  }
  if (local)
    info.state = override_state::local;
  else if (info.owner_path)
    info.state = override_state::ancestor;
  else if (!matches.exact.empty())
    info.state = override_state::direct;
  else if (structural || !matches.descendants.empty())
    info.state = override_state::partial;
  return matches;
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
}
// 只对候选文档操作。所有来源统一检查后才返回可整体替换的快照。
std::optional<diagnostic>
detail::validate_snapshot(const author_documents& docs, const reflection_generation& generation,
                          guid owner, const override_entry* expected, graph* resolved,
                          const std::function<bool(guid, const graph&)>& verify) {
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
    if (verify && !verify(id, nodes))
      return diagnostic{conflict::scope_violation, id};
    if (resolved && id == owner)
      *resolved = nodes;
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
    const caors::patch_operation operation{
        patch.path, caors::replace_value{std::get<caors::value>(patch.action)}};
    auto value = caors::apply_patch(part->data, std::span{&operation, 1});
    if (!value || *value != part->data)
      return diagnostic{conflict::property, id, expected->id};
  }
  return {};
}
caors::result<override_info, diagnostic> query_override(const author_documents& docs, guid owner,
                                                        const property_address& address) {
  auto result = inspect_property(docs, owner, address);
  if (!result)
    return caors::unexpected{result.error()};
  return std::move(result->info);
}
edit_result revert_property(const author_documents& docs, guid owner,
                            const property_address& address, revert_scope scope,
                            const reflection_generation& generation) {
  auto result = inspect_property(docs, owner, address);
  if (!result)
    return caors::unexpected{result.error()};
  if (result->info.owner_path)
    return fail(conflict::property, owner, result->ancestor);
  auto& ids = result->exact;
  if (scope == revert_scope::subtree)
    ids.insert(ids.end(), result->descendants.begin(), result->descendants.end());
  else if (scope != revert_scope::exact)
    return fail(conflict::property, owner);
  return revert_overrides(docs, owner, ids, generation);
}
edit_result revert_overrides(const author_documents& docs, guid owner,
                             std::span<const guid> entries,
                             const reflection_generation& generation) {
  if (!docs.contains(owner))
    return fail(conflict::missing, owner);
  auto candidate = docs;
  if (auto issue = erase_entries(candidate.at(owner).contents, owner, entries))
    return caors::unexpected{*issue};
  if (auto issue = detail::validate_snapshot(candidate, generation, owner))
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
  if (!patch || !std::holds_alternative<caors::value>(patch->action))
    return fail(conflict::property, owner, entry);
  // 复合记录和 GUID 可能包含仅属于当前作用域的引用，未扫描前不能移入共享模板。
  switch (std::get<caors::value>(patch->action).kind()) {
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
  expected.target = document_target(*found);
  auto& address = expected.target.instance_path;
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
  if (auto issue = detail::validate_snapshot(docs, generation, owner, &expected))
    return caors::unexpected{*issue};
  auto candidate = docs;
  if (auto issue = erase_entries(candidate.at(owner).contents, owner, std::span{&entry, 1}))
    return caors::unexpected{*issue};
  if (masks_property(candidate.at(owner).contents, expected.target, *patch)) {
    return fail(conflict::property, owner, entry);
  }
  for (auto id : chain) {
    if (masks_property(candidate.at(id).contents, moved.target, *patch)) {
      return fail(conflict::property, owner, entry);
    }
  }
  auto& target = candidate.at(destination);
  for (auto& op : detail::all_overrides(target.contents))
    if (op.id == entry)
      return fail(conflict::identity, destination, entry);
  target.schemas.try_emplace(patch->type, from.schemas.at(patch->type));
  target.contents.overrides.push_back(std::move(moved));
  if (!target.contents.override_order.empty())
    target.contents.override_order.push_back(entry);
  if (auto issue = detail::validate_snapshot(candidate, generation, owner, &expected))
    return caors::unexpected{*issue};
  return candidate;
}
}
