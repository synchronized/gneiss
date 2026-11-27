// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/scene/detail/component_validation.hpp"
#include <gneiss/engine/core/meta/view.hpp>
#include <gneiss/engine/core/meta/cap/associative.hpp>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/utf8.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/cap/sequence.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>
#include <gneiss/engine/core/meta/resolve_path.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/core/serialization/value.hpp>
#include <gneiss/engine/function/scene/prefab_property_override.hpp>
#include <gneiss/engine/resource/property_edit_policy.hpp>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <type_traits>

namespace {

using namespace gneiss;

[[nodiscard]] bool valid_value(const gneiss::value& value) noexcept {
  if (value.kind() == value_kind::object || value.payload.valueless_by_exception()) {
    return false;
  }
  return std::visit(
      [](const auto& payload) noexcept {
        using value_type = std::decay_t<decltype(payload)>;
        if constexpr (std::is_same_v<value_type, std::monostate>) {
          return false;
        } else if constexpr (std::is_same_v<value_type, float> ||
                             std::is_same_v<value_type, double>) {
          return std::isfinite(payload);
        } else if constexpr (std::is_same_v<value_type, std::string>) {
          return payload.find('\0') == std::string_view::npos && utf8::is_valid(payload);
        } else if constexpr (std::is_same_v<value_type, gneiss::guid>) {
          return static_cast<bool>(payload);
        } else if constexpr (std::is_same_v<value_type, gneiss::math::vector2> ||
                             std::is_same_v<value_type, gneiss::math::vector4> ||
                             std::is_same_v<value_type, gneiss::math::vector3> ||
                             std::is_same_v<value_type, gneiss::math::quaternion> ||
                             std::is_same_v<value_type, math::matrix3> ||
                             std::is_same_v<value_type, math::matrix4>) {
          return std::ranges::all_of(gneiss::math::components(payload),
                                     [](float item) { return std::isfinite(item); });
        } else {
          return true;
        }
      },
      value.payload);
}

void normalize_zero(gneiss::value& value) noexcept {
  std::visit(
      [](auto& payload) noexcept {
        using value_type = std::decay_t<decltype(payload)>;
        if constexpr (std::is_same_v<value_type, float> || std::is_same_v<value_type, double>) {
          if (payload == 0) {
            payload = 0;
          }
        } else if constexpr (std::is_same_v<value_type, gneiss::math::vector2> ||
                             std::is_same_v<value_type, gneiss::math::vector4> ||
                             std::is_same_v<value_type, gneiss::math::vector3> ||
                             std::is_same_v<value_type, gneiss::math::quaternion> ||
                             std::is_same_v<value_type, math::matrix3> ||
                             std::is_same_v<value_type, math::matrix4>) {
          for (auto& item : gneiss::math::components(payload)) {
            if (item == 0.0F) {
              item = 0.0F;
            }
          }
        }
      },
      value.payload);
}

} // namespace

namespace gneiss {

error apply_prefab_override_operation(meta::instance target, const value_operation& operation) {
  auto captured = serialization::capture_value(target.as_const());
  if (!captured)
    return captured.error().error;
  const std::array edits{value_edit{{}, operation}};
  auto updated = apply_value_edits(*captured, edits);
  return updated ? serialization::apply_value(target, *updated).error : updated.error().error;
}

error validate_prefab_property_override(const meta::registry_ref& registry,
                                        const prefab_property_override& value) {
  if (!value.key.target.source_node_uuid || !value.key.target.target_type_guid ||
      !value.key.first_property().is_valid() ||
      validate_value_operation(value.operation).failed()) {
    return error::invalid_argument;
  }
  auto owner = meta::resolve(registry, value.key.target.target_type_guid);
  if (!owner)
    return gneiss::error{gneiss::error::not_found};
  auto field = owner.template capability<gneiss::meta::cap::object>().find_property(
      value.key.first_property());
  if (!field)
    return error::not_found;
  if (!has_flags(field.capabilities(), meta::property_capabilities::writable) ||
      gneiss::is_edit_read_only(field) || value.key.path.size() > 64)
    return error::invalid_argument;
  auto type = field.type();
  for (const auto& step : std::span{value.key.path}.subspan(1)) {
    if (const auto* property = std::get_if<gneiss::property_id>(&step)) {
      auto properties = type.template capability<gneiss::meta::cap::object>().properties();
      if (!type.registered())
        return error::not_found;
      auto found = std::ranges::find(properties, *property, &meta::property::id);
      if (found == properties.end())
        return error::not_found;
      if (!has_flags(found->capabilities(), meta::property_capabilities::writable) ||
          gneiss::is_edit_read_only(*found))
        return error::invalid_argument;
      type = found->type();
    } else {
      if (type.kind() != (std::holds_alternative<std::string>(step) ? meta::type_kind::associative
                                                                    : meta::type_kind::sequence))
        return error::invalid_argument;
      if (std::holds_alternative<std::size_t>(step) &&
          !type.capability<gneiss::meta::cap::sequence>().is_fixed_size())
        return error::unsupported;
      if (const auto* id = std::get_if<guid>(&step);
          id && (!*id || !type.capability<gneiss::meta::cap::sequence>().has_identity()))
        return error::invalid_argument;
      auto element = std::holds_alternative<std::string>(step)
                         ? type.capability<meta::cap::associative>().element_type()
                         : type.capability<meta::cap::sequence>().element_type();
      if (!element)
        return error::unsupported;
      type = element;
    }
  }
  if (!std::holds_alternative<set_value_operation>(value.operation)) {
    if (std::holds_alternative<put_value_operation>(value.operation) ||
        std::holds_alternative<erase_key_operation>(value.operation))
      return type.kind() == meta::type_kind::associative ? error::success : error::invalid_argument;
    const auto sequence = type.capability<gneiss::meta::cap::sequence>();
    return sequence && sequence.has_identity() && !sequence.is_fixed_size()
               ? error::success
               : error::invalid_argument;
  }
  if (validate_persistent_value(value.replacement()).failed())
    return error::invalid_argument;
  switch (type.kind()) {
  case meta::type_kind::scalar:
    if (!valid_value(value.replacement()) || type.scalar_kind() != value.replacement().kind())
      return error::invalid_argument;
    break;
  case meta::type_kind::object:
    if (value.replacement().kind() != value_kind::record ||
        std::get<record_value>(value.replacement().payload).get().type != type.guid())
      return error::invalid_argument;
    break;
  case meta::type_kind::sequence:
    if (value.replacement().kind() != value_kind::sequence)
      return error::invalid_argument;
    break;
  case meta::type_kind::associative:
    if (value.replacement().kind() != value_kind::map)
      return error::invalid_argument;
    break;
  case meta::type_kind::optional:
    if (value.replacement().kind() != value_kind::optional)
      return error::invalid_argument;
    break;
  case meta::type_kind::variant:
    if (value.replacement().kind() != value_kind::variant)
      return error::invalid_argument;
    break;
  case meta::type_kind::reference:
    if (value.replacement().kind() != value_kind::invalid &&
        value.replacement().kind() != value_kind::record &&
        value.replacement().kind() != value_kind::asset_reference)
      return error::invalid_argument;
    break;
  default:
    return error::unsupported;
  }
  return error::success;
}

error set_prefab_property_override(const meta::registry_ref& registry,
                                   std::vector<prefab_property_override>& overrides,
                                   prefab_property_override candidate, gneiss::value source_value) {
  if (!std::holds_alternative<set_value_operation>(candidate.operation))
    return error::invalid_argument;
  auto operation = validate_prefab_property_override(registry, candidate);
  if (operation != error::success) {
    return operation;
  }
  if (validate_persistent_value(source_value).failed())
    return error::invalid_argument;
  if (is_scalar_value_kind(source_value.kind()) &&
      is_scalar_value_kind(candidate.replacement().kind())) {
    if (!valid_value(source_value) || source_value.kind() != candidate.replacement().kind())
      return error::invalid_argument;
    normalize_zero(source_value);
    normalize_zero(candidate.replacement());
  }
  {
    auto pending = overrides;
    // 整项 set 覆盖同一路径及其子路径的旧编辑；其他操作保持原顺序。
    std::erase_if(pending, [&](const auto& old) {
      return old.key.target == candidate.key.target &&
             old.key.path.size() >= candidate.key.path.size() &&
             std::equal(candidate.key.path.begin(), candidate.key.path.end(), old.key.path.begin());
    });
    if (candidate.replacement() != source_value)
      pending.push_back(std::move(candidate));
    overrides.swap(pending);
    return error::success;
  }
}

namespace {
gneiss::error apply_candidate_object(const meta::registry_ref& registry,
                                     const prefab_property_override& value,
                                     const gneiss::value& native, game_object_description& object) {
  auto result = gneiss::error::success;
  const auto is_type = [&](guid type) { return value.key.target.target_type_guid == type; };
  if (is_type(math::transform::type_guid)) {
    auto transform = object.transform;
    auto root = meta::view(registry, transform);
    result = meta::write_path(root, value.key.path, native);
    if (result != gneiss::error::success) {
      return result;
    }
    object.transform = transform;
  } else {
    if (value.key.path.size() != 1)
      return error::unsupported;
    return edit_component(registry, object.components, value.key.target.target_type_guid,
                          value.key.first_property(), native);
  }
  return gneiss::error::success;
}
}

error prepare_prefab_reference(const meta::registry_ref& registry, const prefab_description& source,
                               const prefab_reference_description& reference,
                               prefab_description& output, scene_diagnostic* diagnostic) {
  if (diagnostic)
    *diagnostic = {};
  const auto fail = [&](error status, guid object, guid type, std::string suffix,
                        const char* message) {
    if (diagnostic)
      *diagnostic = {.error = status,
                     .path =
                         "/objects/" + object.string() + "/components/" + type.string() + suffix,
                     .message = message};
    return status;
  };
  auto candidate = source;
  std::vector<std::pair<guid, guid>> keys;
  auto types = component_types();
  for (const auto& change : reference.component_overrides) {
    auto key = std::pair{change.source_node_uuid, change.type_guid};
    if (!key.first || !key.second || std::ranges::find(keys, key) != keys.end())
      return fail(error::invalid_argument, key.first, key.second, {}, "组件覆盖键无效或重复");
    if (std::ranges::find(types, key.second) == types.end())
      return fail(error::unsupported, key.first, key.second, {}, "组件类型没有运行适配器");
    keys.push_back(key);
    auto target = std::ranges::find(candidate.objects, key.first, &game_object_description::uuid);
    if (target == candidate.objects.end())
      return fail(error::not_found, key.first, key.second, {}, "覆盖目标对象已不存在");
    if (std::ranges::any_of(reference.overrides, [&](const auto& v) {
          return v.key.target.source_node_uuid == key.first &&
                 component_description_type(v.key.target.target_type_guid) == key.second &&
                 v.key.target.component_uuid == change.component_uuid;
        }))
      return fail(error::invalid_argument, key.first, key.second, {}, "结构覆盖与属性覆盖矛盾");
    if (change.added) {
      if (!*change.added || (*change.added)->guid(registry) != key.second)
        return fail(error::invalid_argument, key.first, key.second, {}, "新增描述类型不匹配");
      if (target->components.find(registry, key.second))
        return fail(error::invalid_state, key.first, key.second, {},
                    "来源已存在实例新增的同类型组件");
      auto entries = target->components.entries();
      auto identified = with_component_identity(registry, *change.added, change.component_uuid);
      if (!identified)
        return identified.error();
      entries.push_back(std::move(*identified));
      auto status = target->components.replace(entries);
      if (status.failed())
        return status;
    } else {
      if (!change.component_uuid ||
          target->components.identity(registry, key.second) != change.component_uuid)
        return fail(error::not_found, key.first, key.second, {}, "来源组件身份已失效");
      target->components.erase(registry, key.second);
    }
  }
  // 提前定位每条属性覆盖；成组应用仍在下一步统一校验跨字段约束。
  for (const auto& entry : reference.overrides) {
    const auto& key = entry.key;
    std::string path = gneiss::property_path_text(key.path);
    auto object = std::ranges::find(candidate.objects, key.target.source_node_uuid,
                                    &game_object_description::uuid);
    auto status = validate_prefab_property_override(registry, entry);
    if (status.failed() || object == candidate.objects.end())
      return fail(status.failed() ? status : error{error::not_found}, key.target.source_node_uuid,
                  key.target.target_type_guid, path, "属性覆盖目标不存在或类型不匹配");
    if (key.target.target_type_guid != math::transform::type_guid) {
      auto* component = object->components.find(
          registry, component_description_type(key.target.target_type_guid));
      if (!component || !key.target.component_uuid ||
          object->components.identity(registry,
                                      component_description_type(key.target.target_type_guid)) !=
              key.target.component_uuid)
        return fail(error::not_found, key.target.source_node_uuid, key.target.target_type_guid,
                    path, "属性覆盖对应的来源组件已不存在");
      // 路径在顺序应用时定位：前一条 insert 可能刚创建本条操作的目标。
    }
  }
  auto status = prepare_prefab_description(registry, candidate, reference.overrides, output);
  if (status.failed() && diagnostic)
    *diagnostic = {.error = status, .message = "Prefab 覆盖后的组件校验失败"};
  return status;
}

gneiss::error prepare_prefab_description(const meta::registry_ref& registry,
                                         const prefab_description& source,
                                         std::span<const prefab_property_override> overrides,
                                         prefab_description& output) {
  auto candidate = source;
  for (const auto& value : overrides) {
    const auto validation = validate_prefab_property_override(registry, value);
    if (validation != gneiss::error::success) {
      return validation;
    }
    auto found = std::ranges::find(candidate.objects, value.key.target.source_node_uuid,
                                   &game_object_description::uuid);
    if (found == candidate.objects.end()) {
      return gneiss::error::not_found;
    }
    if (found->uuid == candidate.root_uuid &&
        value.key.target.target_type_guid == math::transform::type_guid)
      return error::invalid_argument;
    if (value.key.target.target_type_guid != math::transform::type_guid &&
        (!value.key.target.component_uuid ||
         found->components.identity(
             registry, component_description_type(value.key.target.target_type_guid)) !=
             value.key.target.component_uuid))
      return error::not_found;
    // 描述类型的全部叶覆盖在同一副本中应用，再检查跨字段约束。
    if (found->components.find(registry, value.key.target.target_type_guid))
      continue;
    if (!std::holds_alternative<set_value_operation>(value.operation))
      return error::unsupported;
    const auto* scalar = &value.replacement();
    if (!is_scalar_value_kind(scalar->kind()) || value.key.path.size() != 1)
      return error::unsupported;
    const auto result = apply_candidate_object(registry, value, *scalar, *found);
    if (result != gneiss::error::success) {
      return result;
    }
  }
  for (auto& object : candidate.objects) {
    for (const auto& component : object.components) {
      const auto matches = [&](const prefab_property_override& entry) {
        return entry.key.target.source_node_uuid == object.uuid &&
               entry.key.target.target_type_guid == component->guid(registry);
      };
      if (!std::ranges::any_of(overrides, matches))
        continue;
      auto changed = modify_component(registry, component, [&](meta::instance root) -> error {
        auto captured = serialization::capture_value(root.as_const());
        if (!captured)
          return captured.error().error;
        std::vector<value_edit> edits;
        for (const auto& entry : overrides)
          if (matches(entry))
            edits.push_back({entry.key.path, entry.operation});
        auto updated = apply_value_edits(*captured, edits);
        if (!updated)
          return updated.error().error;
        return serialization::apply_value(root, *updated).error;
      });
      if (!changed)
        return changed.error();
      object.components.set(registry, std::move(*changed));
    }
    auto status = validate_scene_components(registry, object);
    if (status.failed())
      return status;
  }
  output = std::move(candidate);
  return gneiss::error::success;
}

} // namespace gneiss
