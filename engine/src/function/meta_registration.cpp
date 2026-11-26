// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/serialization/builtin_registration.hpp>
#include <gneiss/engine/resource/builtin_resource_registration.hpp>
#include <gneiss/engine/function/scene/composition.hpp>
#include <gneiss/engine/function/scene/component_registration.hpp>
#include <mutex>
#include <new>
namespace gneiss {
// 尚未迁移的离线作者工具和测试从这里接入默认表。
result<composed_scene>
compose_scene(const scene_description& description,
              const std::map<std::string, const prefab_description*, std::less<>>& sources) {
  return compose_scene(meta::default_registry(), description, sources);
}
result<prefab_replay_result>
replay_prefab_reference(const prefab_description& source,
                        const prefab_reference_description& reference) {
  return replay_prefab_reference(meta::default_registry(), source, reference);
}
error prepare_prefab_reference(const prefab_description& source,
                               const prefab_reference_description& reference,
                               prefab_description& output, scene_diagnostic* diagnostic) {
  return prepare_prefab_reference(meta::default_registry(), source, reference, output, diagnostic);
}
error prepare_prefab_description(const prefab_description& source,
                                 std::span<const prefab_property_override> overrides,
                                 prefab_description& output) {
  return prepare_prefab_description(meta::default_registry(), source, overrides, output);
}
error validate_prefab_property_override(const prefab_property_override& value) {
  return validate_prefab_property_override(meta::default_registry(), value);
}
result<component_description> modify_component(const component_description& source,
                                               const std::function<error(meta::instance)>& change) {
  return modify_component(meta::default_registry(), source, change);
}
error edit_component(component_descriptions& values, guid type, property_id property,
                     const value& input) {
  return edit_component(meta::default_registry(), values, type, property, input);
}
error validate_components(const component_descriptions& values) {
  return validate_components(meta::default_registry(), values);
}
bool equal_components(const component_descriptions& a, const component_descriptions& b) {
  return equal_components(meta::default_registry(), a, b);
}
result<std::vector<render_resource_source>>
component_dependencies(const component_descriptions& values) {
  return component_dependencies(meta::default_registry(), values);
}
result<std::vector<render_resource_source>> scene_dependencies(const composed_scene& scene) {
  return scene_dependencies(meta::default_registry(), scene);
}
result<world_owner> create_native() { return create_native(meta::default_registry()); }

result<meta::registry_ref>
create_engine_registry(error (*register_project)(meta::registry_builder&)) {
  meta::registry_builder builder;
  auto status = serialization::register_builtin_types(builder);
  if (status.ok())
    status = register_builtin_resource_types(builder);
  if (status.ok() && register_project)
    status = register_project(builder);
  if (status.failed())
    return status;
  return builder.freeze();
}
result<meta::registry_ref> initialize_meta(meta_registration_callback callback) {
  static std::mutex mutex;
  static bool attempted = false;
  static result<meta::registry_ref> published = error::not_ready;
  const std::scoped_lock lock(mutex);
  if (attempted)
    return callback ? result<meta::registry_ref>{error::invalid_state} : published;
  attempted = true;
  // 预期失败保留终态；意外异常向执行边界传播，不允许后续调用误报成功。
  published = error::internal;

  auto registry = meta::default_registry();
  auto status = serialization::register_builtin_types(registry);
  if (status.ok())
    status = register_builtin_resource_types();
  if (status.ok() && callback)
    status = callback();
  if (status.ok())
    status = meta::freeze(registry);
  published = status.failed() ? result<meta::registry_ref>{status} : std::move(registry);
  return published;
}
}
