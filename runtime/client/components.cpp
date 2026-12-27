// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "components.h"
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
  if (types.type<model>(caors::stable_type_id::literal("8c7e61c1-74c3-4c88-a3fe-b59010dd5509"))
          .property<&model::geometry>("geometry")(field{.required = true})
          .property<&model::color>("color")(field{.required = true})
          .property<&model::metallic>("metallic")(field{.required = true})
          .property<&model::roughness>("roughness")(field{.required = true})
          .property<&model::spin>("spin")(field{.required = true})
          .capability<ecs::component>(
              {ecs::component_adapter::describe<model>(ecs::component_role::authoring, true)})
          .metadata(record{})
          .commit()
          .failed())
    return false;
  if (types
          .type<mesh_instance>(
              caors::stable_type_id::literal("bd12bbb6-3cd5-4bfe-a61f-bb69cb89f196"))
          .property<&mesh_instance::geometry>("geometry")(field{.required = true})
          .property<&mesh_instance::surface>("surface")(field{.required = true})
          .property<&mesh_instance::additional_surfaces>("additional_surfaces")(field{})
          .property<&mesh_instance::spin>("spin")(field{.required = true})
          .capability<ecs::component>({ecs::component_adapter::describe<mesh_instance>(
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
  return true;
}
}
