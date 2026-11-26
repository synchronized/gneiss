// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <gneiss/engine/core/meta/value_ref.hpp>
#include <gneiss/engine/core/meta/view.hpp>
#include "documents/prefab_edit.hpp"
#include <algorithm>
#include <array>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/resource/property_edit_policy.hpp>
#include <gneiss/engine/core/serialization/value.hpp>
#include <gneiss/engine/function/scene/component_registration.hpp>
namespace gneiss::editor {
using namespace gneiss;
namespace {
error collect_component_overrides(meta::const_instance source, meta::const_instance candidate,
                                  prefab_property_override_key key,
                                  std::vector<prefab_property_override>& output,
                                  unsigned depth = 0) {
  if (depth > 64 || source.type().id() != candidate.type().id())
    return error::invalid_argument;
  if (source.type().kind() == meta::type_kind::object) {
    auto properties = source.type().template capability<gneiss::meta::cap::object>().properties();
    if (!source.type().registered())
      return error::not_found;
    for (const auto& property : properties) {
      // 派生运行状态仍可保存，但不因普通组件编辑生成实例属性覆盖。
      if (!meta::has_flags(property.capabilities(), meta::property_capabilities::writable) ||
          gneiss::is_edit_read_only(property))
        continue;
      auto left = property.bind(source), right = property.bind(candidate);
      if (!left)
        return left.error();
      if (!right)
        return right.error();
      auto next = key;
      next.path.emplace_back(property.id());
      auto left_value = left->get();
      if (!left_value)
        return left_value.error();
      auto right_value = right->get();
      if (!right_value)
        return right_value.error();
      auto status = collect_component_overrides(left_value->try_borrow_const(),
                                                right_value->try_borrow_const(), std::move(next),
                                                output, depth + 1);
      if (status.failed())
        return status;
    }
    return error::success;
  }
  auto before = serialization::capture_value(source),
       after = serialization::capture_value(candidate);
  if (!before)
    return before.error().error;
  if (!after)
    return after.error().error;
  auto edits = diff_values(*before, *after);
  if (!edits)
    return edits.error();
  for (auto& edit : *edits) {
    auto target = key;
    target.path.insert(target.path.end(), edit.path.begin(), edit.path.end());
    output.push_back({std::move(target), std::move(edit.operation)});
  }
  return error::success;
}
result<prefab_edit_candidate>
prepare_property_edit(const meta::registry_ref& registry, const prefab_description& source,
                      const prefab_reference_description& reference, guid source_node,
                      guid target_type, meta::const_instance original, meta::const_instance current,
                      meta::const_instance replacement) {
  auto prior = replay_prefab_reference(registry, source, reference);
  if (!prior)
    return prior.error();
  std::vector<prefab_property_override> touched;
  auto status = collect_component_overrides(current, replacement, {}, touched);
  if (status.failed())
    return status;
  auto overlaps = [](const auto& left, const auto& right) {
    const auto length = std::min(left.size(), right.size());
    return std::equal(left.begin(), left.begin() + length, right.begin());
  };
  auto object = std::ranges::find(source.objects, source_node, &game_object_description::uuid);
  const auto identity = target_type == math::transform::type_guid
                            ? guid{}
                            : object->components.identity(registry, target_type);
  prefab_edit_candidate output{reference, {}};
  auto& pending = output.reference.overrides;
  pending.clear();
  for (std::size_t i = 0; i < reference.overrides.size(); ++i) {
    const auto& old = reference.overrides[i];
    if (old.key.target.source_node_uuid != source_node ||
        component_description_type(old.key.target.target_type_guid) != target_type ||
        old.key.target.component_uuid != identity) {
      pending.push_back(old);
      continue;
    }
    const bool conflict = std::ranges::any_of(prior->conflicts, [&](const auto& item) {
      return item.section == prefab_override_section::property && item.index == i;
    });
    const bool changed = std::ranges::any_of(
        touched, [&](const auto& item) { return overlaps(old.key.path, item.key.path); });
    if (conflict && !changed)
      pending.push_back(old);
  }
  status = collect_component_overrides(
      original, replacement, {.target = {source_node, target_type, identity}, .path = {}}, pending);
  if (status.failed())
    return status;
  auto replayed = replay_prefab_reference(registry, source, output.reference);
  if (!replayed)
    return replayed.error();
  output.effective = std::move(replayed->description);
  output.conflicts = std::move(replayed->conflicts);
  return output;
}
}

result<prefab_edit_candidate>
prepare_prefab_component_edit(const meta::registry_ref& registry, const prefab_description& source,
                              const prefab_reference_description& reference, guid source_node,
                              const component_description& current,
                              const component_description& replacement) {
  if (!source_node || !current || !replacement ||
      current->guid(registry) != replacement->guid(registry))
    return error::invalid_argument;
  auto object = std::ranges::find(source.objects, source_node, &game_object_description::uuid);
  if (object == source.objects.end())
    return error::not_found;
  const auto* original = object->components.find(registry, replacement->guid(registry));
  auto structural = std::ranges::find_if(reference.component_overrides, [&](const auto& entry) {
    return entry.source_node_uuid == source_node && entry.type_guid == replacement->guid(registry);
  });
  // 编辑已有本地组件不改变其增删语义；移除来源组件不能被属性编辑隐式恢复。
  if (structural != reference.component_overrides.end() && (!structural->added || original))
    return error::invalid_state;
  if (!original && structural == reference.component_overrides.end())
    return error::not_found;
  if (structural != reference.component_overrides.end() &&
      (!*structural->added || (*structural->added)->guid(registry) != replacement->guid(registry)))
    return error::invalid_argument;
  auto valid = validate_components(registry, component_descriptions{replacement});
  if (valid.failed())
    return valid;
  if (!original) {
    prefab_edit_candidate output{reference, {}};
    const auto index = static_cast<std::size_t>(structural - reference.component_overrides.begin());
    auto identified = with_component_identity(registry, replacement, structural->component_uuid);
    if (!identified)
      return identified.error();
    output.reference.component_overrides[index].added = std::move(*identified);
    auto replayed = replay_prefab_reference(registry, source, output.reference);
    if (!replayed)
      return replayed.error();
    for (const auto& conflict : replayed->conflicts) {
      const auto& target =
          conflict.section == prefab_override_section::component
              ? prefab_property_target{output.reference.component_overrides[conflict.index]
                                           .source_node_uuid,
                                       output.reference.component_overrides[conflict.index]
                                           .type_guid}
              : output.reference.overrides[conflict.index].key.target;
      if (target.source_node_uuid == source_node &&
          component_description_type(target.target_type_guid) == replacement->guid(registry))
        return conflict.diagnostic.error;
    }
    output.effective = std::move(replayed->description);
    output.conflicts = std::move(replayed->conflicts);
    return output;
  }
  auto before = (*original)->view(registry), after = replacement->view(registry),
       current_view = current->view(registry);
  if (!before)
    return before.error();
  if (!after)
    return after.error();
  if (!current_view)
    return current_view.error();
  return prepare_property_edit(registry, source, reference, source_node,
                               replacement->guid(registry), *before, *current_view, *after);
}
result<prefab_edit_candidate> prepare_prefab_component_override(
    const meta::registry_ref& registry, const prefab_description& source,
    const prefab_reference_description& reference, guid source_node, guid type,
    const component_description& added, bool removed,
    std::span<const prefab_property_override> properties, guid component_uuid) {
  if (!source_node || !type || (added && removed) || ((added || removed) && !properties.empty()) ||
      (added && added->guid(registry) != type))
    return error::invalid_argument;
  if (std::ranges::find(source.objects, source_node, &game_object_description::uuid) ==
      source.objects.end())
    return error::not_found;
  prefab_edit_candidate output{reference, {}};
  auto& pending = output.reference;
  std::erase_if(pending.component_overrides, [&](const auto& value) {
    return value.source_node_uuid == source_node && value.type_guid == type;
  });
  std::erase_if(pending.overrides, [&](const auto& value) {
    return value.key.target.source_node_uuid == source_node &&
           component_description_type(value.key.target.target_type_guid) == type;
  });
  if (added || removed) {
    auto object = std::ranges::find(source.objects, source_node, &game_object_description::uuid);
    guid identity = component_uuid ? component_uuid
                    : removed      ? object->components.identity(registry, type)
                                   : guid::generate();
    auto prior = std::ranges::find_if(reference.component_overrides, [&](const auto& item) {
      return item.source_node_uuid == source_node && item.type_guid == type && item.added;
    });
    if (added && !component_uuid && prior != reference.component_overrides.end())
      identity = prior->component_uuid;
    std::optional<component_description> identified;
    if (added) {
      auto copied = with_component_identity(registry, added, identity);
      if (!copied)
        return copied.error();
      identified = std::move(*copied);
    }
    pending.component_overrides.push_back({source_node, type, std::move(identified), identity});
  }
  for (const auto& value : properties) {
    if (value.key.target.source_node_uuid != source_node ||
        component_description_type(value.key.target.target_type_guid) != type)
      return error::invalid_argument;
    pending.overrides.push_back(value);
  }
  auto replayed = replay_prefab_reference(registry, source, pending);
  if (!replayed)
    return replayed.error();
  for (const auto& conflict : replayed->conflicts) {
    const auto edited =
        conflict.section == prefab_override_section::component
            ? pending.component_overrides[conflict.index].source_node_uuid == source_node &&
                  pending.component_overrides[conflict.index].type_guid == type
            : pending.overrides[conflict.index].key.target.source_node_uuid == source_node &&
                  component_description_type(
                      pending.overrides[conflict.index].key.target.target_type_guid) == type;
    if (edited)
      return conflict.diagnostic.error;
  }
  output.effective = std::move(replayed->description);
  output.conflicts = std::move(replayed->conflicts);
  return output;
}
result<prefab_edit_candidate>
prepare_prefab_transform_edit(const meta::registry_ref& registry, const prefab_description& source,
                              const prefab_reference_description& reference, guid source_node,
                              const math::transform& current, const math::transform& replacement) {
  if (!source_node || source_node == source.root_uuid || !math::is_valid_transform(replacement))
    return error::invalid_argument;
  auto object = std::ranges::find(source.objects, source_node, &game_object_description::uuid);
  if (object == source.objects.end())
    return error::not_found;
  auto before = meta::view(registry, std::as_const(object->transform));
  auto now = meta::view(registry, std::as_const(current));
  auto after = meta::view(registry, std::as_const(replacement));
  return prepare_property_edit(registry, source, reference, source_node, math::transform::type_guid,
                               before, now, after);
}
result<std::vector<prefab_property_override>>
prepare_mesh_component_overrides(const meta::registry_ref& registry, guid source_node,
                                 guid component_uuid, const mesh_component_description& original,
                                 const mesh_component_description& replacement,
                                 std::span<const prefab_property_override> existing) {
  std::vector<prefab_property_override> pending(existing.begin(), existing.end());
  const std::array originals{original.mesh_uri, original.material_uri};
  const std::array replacements{replacement.mesh_uri, replacement.material_uri};
  for (std::size_t i = 0; i < originals.size(); ++i) {
    auto status = set_prefab_property_override(
        registry, pending,
        {.key = {.target = {.source_node_uuid = source_node,
                            .target_type_guid = mesh_component_description::type_guid,
                            .component_uuid = component_uuid},
                 .path = {gneiss::property_id{static_cast<std::uint32_t>(i + 1)}}},
         .operation = gneiss::value{replacements[i]}},
        gneiss::value{originals[i]});
    if (status.failed())
      return status;
  }
  return pending;
}
}
