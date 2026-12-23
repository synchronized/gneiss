// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "graph_codec.h"
#include <algorithm>
#include <set>
#include <string_view>
#include <unordered_map>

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
        else if constexpr (requires { step.index; })
          return step.index == other->index;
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
struct layer_effect {
  guid instance_source{};
  std::size_t prefix_size{};
  bool local{}, active{}, masked{};
};
// 严格合成成功后，逆序查找当前地址最后一次创建。此前的同址操作只属于旧实例。
layer_effect inspect_layer(std::span<const detail::scoped_override> ordered,
                           const object_address& target, const property_override& patch,
                           guid entry = {}) {
  layer_effect effect;
  for (auto item : std::views::reverse(ordered)) {
    if (entry && item.op->id == entry) {
      effect.active = true;
      continue;
    }
    if (const auto* add = std::get_if<add_prefab_instance>(&item.op->action)) {
      auto scope = document_target(item);
      scope.instance_path.push_back(scope.object_id);
      if (scope.instance_path.size() <= target.instance_path.size() &&
          std::equal(scope.instance_path.begin(), scope.instance_path.end(),
                     target.instance_path.begin())) {
        effect.instance_source = add->source.id();
        effect.prefix_size = scope.instance_path.size();
        break;
      }
      continue;
    }
    if (document_target(item) != target) {
      continue;
    }
    const auto* add = std::get_if<add_component>(&item.op->action);
    if (std::holds_alternative<add_object>(item.op->action) ||
        (add && add->component.instance_id == patch.component)) {
      effect.local = true;
      break;
    }
    auto* other = std::get_if<property_override>(&item.op->action);
    if (!other || other->component != patch.component) {
      continue;
    }
    if (std::holds_alternative<caors::value>(other->action)) {
      effect.masked |= prefix(other->path, patch.path) || prefix(patch.path, other->path);
    } else if (!std::holds_alternative<move_element>(other->action)) {
      effect.masked |= affects_element(*other, patch.path);
    }
  }
  return effect;
}
// 按 Caors 步骤的实际类型和值分支。键哈希相同仍须比较完整的步骤。
struct step_hash {
  std::size_t operator()(const caors::value_step& step) const {
    if (const auto* field = std::get_if<caors::property_step>(&step)) {
      return std::hash<std::string_view>{}(field->name);
    }
    if (const auto* id = std::get_if<caors::identity_step>(&step)) {
      return caors::guid_hash{}(id->identity);
    }
    if (const auto* key = std::get_if<caors::key_step>(&step)) {
      return key->key.hash();
    }
    if (const auto* tag = std::get_if<caors::tagged_step>(&step)) {
      if (const auto* global = std::get_if<caors::global_tag>(&tag->tag)) {
        return caors::guid_hash{}(global->id);
      }
      const auto& scoped = std::get<caors::scoped_tag>(tag->tag);
      return caors::guid_hash{}(scoped.domain) ^ scoped.id;
    }
    return std::get<caors::index_step>(step).index;
  }
};
struct step_equal {
  bool operator()(const caors::value_step& a, const caors::value_step& b) const {
    return same_step(a, b);
  }
};
struct path_node {
  std::unordered_map<caors::value_step, std::unique_ptr<path_node>, step_hash, step_equal> children;
  std::vector<guid> replacements;
  bool failed_here{}, failed_below{}, structural{}, inserted{}, removed{};

  path_node& child(const caors::value_step& step) {
    auto& next = children[step];
    if (!next) {
      next = std::make_unique<path_node>();
    }
    return *next;
  }
  void collect(std::vector<guid>& ids, bool subtree) const {
    ids.insert(ids.end(), replacements.begin(), replacements.end());
    if (subtree) {
      for (const auto& [step, next] : children) {
        next->collect(ids, true);
      }
    }
  }
};
struct component_index {
  const caors::value* data{};
  bool local{}, failed{};
  std::unique_ptr<path_node> root;

  struct match {
    override_info info;
    const path_node* node;
    guid ancestor{};
  };
  match lookup(const caors::value_path& path) const {
    match result{{}, root.get()};
    auto& [info, node, ancestor] = result;
    bool is_local = local;
    info.has_conflict = failed;
    std::size_t depth = 0;
    std::size_t owner_depth = 0;
    for (const auto& step : path) {
      if (node == nullptr) {
        break;
      }
      info.has_conflict |= node->failed_here;
      is_local |= node->inserted;
      if (!node->replacements.empty()) {
        ancestor = node->replacements.front();
        owner_depth = depth;
      }
      auto next = node->children.find(step);
      node = next == node->children.end() ? nullptr : next->second.get();
      ++depth;
    }
    if (ancestor) {
      info.owner_path = path;
      info.owner_path->resize(owner_depth);
    }
    if (node != nullptr) {
      info.has_conflict |= node->failed_here || node->failed_below;
      is_local |= node->inserted;
      if (node->removed) {
        info.state = override_state::partial;
        return result;
      }
    }
    if (is_local) {
      info.state = override_state::local;
    } else if (ancestor) {
      info.state = override_state::ancestor;
    } else if (node != nullptr && !node->replacements.empty()) {
      info.state = override_state::direct;
    } else if (node != nullptr && (node->structural || !node->children.empty())) {
      info.state = override_state::partial;
    }
    return result;
  }
  void record(const property_override& patch, guid entry, bool conflict_found) {
    if (!root) {
      root = std::make_unique<path_node>();
    }
    auto* node = root.get();
    std::size_t depth = 0;
    for (const auto& step : patch.path) {
      node->failed_below |= conflict_found;
      if (++depth > 64) {
        return;
      }
      node = &node->child(step);
    }
    if (std::holds_alternative<caors::value>(patch.action)) {
      node->replacements.push_back(entry);
      node->failed_here |= conflict_found;
      return;
    }
    // 结构冲突影响容器与指定元素，不污染同容器中的其他身份。
    node->structural = true;
    node->failed_below |= conflict_found;
    auto& element = node->child(caors::identity_step{detail::element_id(patch)});
    element.structural = true;
    element.failed_here |= conflict_found;
    if (!conflict_found && !std::holds_alternative<move_element>(patch.action)) {
      element.inserted = std::holds_alternative<insert_element>(patch.action);
      element.removed = !element.inserted;
    }
  }
};
}
// 索引中的值只借用同一快照已完成合成的图。整体移动快照不会移动图中的记录。
struct override_resolution::index {
  guid owner;
  graph objects;
  replay_report report;
  bool conflicts{};
  std::map<component_address, component_index> components;

  caors::result<override_info, diagnostic> inspect(const property_address& address,
                                                   std::vector<guid>* ids = nullptr,
                                                   bool subtree = false) const {
    if (!address.component.component_id || !address.component.object.object_id ||
        address.path.size() > 64 ||
        std::ranges::any_of(
            address.path,
            [](auto& step) { return std::holds_alternative<caors::index_step>(step); }) ||
        !caors::encode_value_path(address.path)) {
      return fail(conflict::property, owner);
    }
    auto found = components.find(address.component);
    if (found == components.end()) {
      return fail(conflict::missing, owner);
    }
    const auto& component = found->second;
    auto match = component.lookup(address.path);
    if (!match.info.has_conflict) {
      if (component.data == nullptr) {
        return fail(conflict::missing, owner);
      }
      if (!(match.node != nullptr && match.node->removed) &&
          !caors::read_path(*component.data, address.path)) {
        return fail(conflict::property, owner);
      }
    }
    if (ids != nullptr) {
      if (match.info.owner_path) {
        return fail(conflict::property, owner, match.ancestor);
      }
      if (match.node != nullptr) {
        match.node->collect(*ids, subtree);
      }
    }
    return std::move(match.info);
  }
};
override_resolution::override_resolution(std::unique_ptr<index> data) : index_(std::move(data)) {}
override_resolution::override_resolution(override_resolution&&) noexcept = default;
override_resolution& override_resolution::operator=(override_resolution&&) noexcept = default;
override_resolution::~override_resolution() = default;
const graph& override_resolution::objects() const& { return index_->objects; }
std::span<const replay_item> override_resolution::diagnostics() const& { return index_->report; }
bool override_resolution::has_conflicts() const { return index_->conflicts; }
caors::result<override_info, diagnostic>
override_resolution::query(const property_address& address) const {
  return index_->inspect(address);
}
caors::result<override_resolution, diagnostic> resolve_overrides(const author_documents& docs,
                                                                 guid owner) {
  if (!owner || !docs.contains(owner)) {
    return fail(conflict::missing, owner);
  }
  const auto& doc = docs.at(owner);
  prefab_library library;
  for (const auto& [id, source] : docs) {
    if (source.kind == document_kind::prefab) {
      library.emplace(id, prefab_document{source.base, source.contents});
    }
  }
  auto data = std::make_unique<override_resolution::index>();
  data->owner = owner;
  for (const auto& obj : doc.contents.objects) {
    for (const auto& part : obj.components) {
      data->components[{obj.address, part.instance_id}].local = true;
    }
  }
  // 操作和诊断留在作者文档及报告里。删除提交后，属性索引不再代表旧对象。
  auto retire = [&](const object_address& address) {
    auto it = data->components.lower_bound({address, {}});
    while (it != data->components.end() && it->first.object == address) {
      it = data->components.erase(it);
    }
  };
  auto record = [&](const override_entry& op, replay_state state) {
    const bool failed = state == replay_state::conflict || state == replay_state::dependency_failed;
    data->conflicts |= failed;
    if (const auto* add = std::get_if<add_component>(&op.action)) {
      auto& part = data->components[{op.target, add->component.instance_id}];
      part.local |= !failed;
      part.failed |= failed;
    } else if (const auto* remove = std::get_if<remove_component>(&op.action)) {
      component_address address{op.target, remove->instance_id};
      if (failed) {
        data->components[address].failed = true;
      } else {
        data->components.erase(address);
      }
    } else if (const auto* patch = std::get_if<property_override>(&op.action)) {
      data->components[{op.target, patch->component}].record(*patch, op.id, failed);
    }
  };
  auto candidate = detail::inspect_graph(doc, owner, library, data->report, {record, retire});
  if (!candidate) {
    auto error = candidate.error();
    if (!error.source) {
      error.source = owner;
    }
    return caors::unexpected{error};
  }
  data->objects = std::move(*candidate);
  for (const auto& obj : data->objects) {
    for (const auto& part : obj.components) {
      data->components[{obj.address, part.instance_id}].data = &part.data;
    }
  }
  return override_resolution{std::move(data)};
}
namespace {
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
  auto resolution = resolve_overrides(docs, owner);
  if (!resolution) {
    return caors::unexpected{resolution.error()};
  }
  return resolution->query(address);
}
edit_result revert_property(const author_documents& docs, guid owner,
                            const property_address& address, revert_scope scope,
                            const reflection_generation& generation) {
  auto resolution = resolve_overrides(docs, owner);
  if (!resolution) {
    return caors::unexpected{resolution.error()};
  }
  if (scope != revert_scope::exact && scope != revert_scope::subtree) {
    return fail(conflict::property, owner);
  }
  std::vector<guid> ids;
  auto result = resolution->index_->inspect(address, &ids, scope == revert_scope::subtree);
  if (!result)
    return caors::unexpected{result.error()};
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
  auto layer = inspect_layer(*ordered, expected.target, *patch, entry);
  if (!layer.active || layer.local) {
    return fail(conflict::scope_violation, owner, entry);
  }
  // 覆盖新增的实例优先于初始声明。跨入来源时只移除实际创建作用域的前缀。
  guid source = from.base.id();
  if (layer.instance_source) {
    source = layer.instance_source;
    auto relative = std::span{address}.subspan(layer.prefix_size);
    moved.target.instance_path.assign(relative.begin(), relative.end());
  } else if (!address.empty()) {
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
  if (layer.masked) {
    return fail(conflict::property, owner, entry);
  }
  for (auto id : chain) {
    auto entries = detail::ordered_overrides(candidate.at(id).contents);
    if (!entries) {
      return fail(conflict::dependency, id, entry);
    }
    auto intermediate = inspect_layer(*entries, moved.target, *patch);
    if (intermediate.local || intermediate.instance_source || intermediate.masked) {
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
