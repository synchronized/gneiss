// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/world/component.hpp"
#include <caors/integration/math_type_declaration.h>
#include <caors/meta/registry_builder.h>
#include <caors/serialization/metadata.h>

namespace gneiss {
// 由宿主组合运行时能力，数据层与离线工具无需依赖 EnTT。
bool register_scene_components(caors::meta::registry_builder& types) {
  using namespace caors;
  constexpr auto record = serialization::record{serialization::record_policy::all, 1};
  if (types.type<vec3>(declared_stable_type_id<vec3>(), declared_type_name<vec3>())
          .property<&vec3::x>("x")
          .property<&vec3::y>("y")
          .property<&vec3::z>("z")
          .metadata(record)
          .commit()
          .failed())
    return false;
  if (types.type<quat>(declared_stable_type_id<quat>(), declared_type_name<quat>())
          .property<&quat::x>("x")
          .property<&quat::y>("y")
          .property<&quat::z>("z")
          .property<&quat::w>("w")
          .metadata(record)
          .commit()
          .failed())
    return false;
  return !types
              .type<transform>(declared_stable_type_id<transform>(),
                               declared_type_name<transform>())
              .property<&transform::translation>("translation")
              .property<&transform::rotation>("rotation")
              .property<&transform::scale>("scale")
              .metadata(record)
              .capability<ecs::component>({ecs::component_adapter::describe<caors::transform>(
                  ecs::component_role::authoring, true)})
              .commit()
              .failed();
}
}
