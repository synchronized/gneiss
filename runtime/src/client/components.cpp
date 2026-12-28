// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "components.h"
#include "compatibility.h"
#include <caors/serialization/metadata.h>
#include <gneiss/function/ecs/component.h>

namespace gneiss::client_scene {
bool register_types(caors::meta::registry_builder& types) {
  using namespace caors::serialization;
  using extract::camera;
  using extract::sun;
  if (types.type<camera>(caors::stable_type_id::literal("81c4ae74-9216-4fd7-a555-f3399c974776"))
          .property<&camera::near_distance>("near_distance")(field{.required = true})
          .property<&camera::far_distance>("far_distance")(field{.required = true})
          .property<&camera::vertical_fov>("vertical_fov")(field{.required = true})
          .capability<ecs::component>(
              {ecs::component_adapter::describe<camera>(ecs::component_role::authoring, true)})
          .metadata(record{})
          .commit()
          .failed())
    return false;
  if (types.type<sun>(caors::stable_type_id::literal("c3b34126-12f2-45c5-902c-a6e07fa6fb16"))
          .property<&sun::lux>("lux")(field{.required = true})
          .property<&sun::color>("color")(field{.required = true})
          .capability<ecs::component>(
              {ecs::component_adapter::describe<sun>(ecs::component_role::authoring, true)})
          .metadata(record{})
          .commit()
          .failed())
    return false;
  if (types
          .type<rotation_speed>(
              caors::stable_type_id::literal("e3d38a4b-802d-4a84-994e-a077a8ef72e8"))
          .property<&rotation_speed::spin>("spin")(field{.required = true})
          .capability<ecs::component>({ecs::component_adapter::describe<rotation_speed>(
              ecs::component_role::authoring, true)})
          .metadata(record{})
          .commit()
          .failed())
    return false;
  if (types
          .type<environment>(caors::stable_type_id::literal("9b9411d3-edbd-4818-9103-002a75f6e83a"))
          .property<&environment::faces>("faces")(field{.required = true})
          .capability<ecs::component>(
              {ecs::component_adapter::describe<environment>(ecs::component_role::authoring, true)})
          .metadata(record{})
          .commit()
          .failed())
    return false;
  return register_previous_types(types);
}
}
