// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/integration/math_type_declaration.h>
#include <caors/meta/registry_builder.h>
#include <caors/serialization/metadata.h>
#include <gneiss/resource/scene/graph.h>

namespace gneiss {

bool scene::register_transforms(caors::meta::registry_builder& types, ecs::component_ops ops) {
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
  auto pose =
      types.type<transform>(declared_stable_type_id<transform>(), declared_type_name<transform>());
  pose.property<&transform::translation>("translation")
      .property<&transform::rotation>("rotation")
      .property<&transform::scale>("scale")
      .metadata(record);
  if (ops.adapter())
    pose.capability<ecs::component>({ops});
  return !pose.commit().failed();
}
}
