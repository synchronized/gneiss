// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "compatibility.h"
#include <caors/serialization/metadata.h>
#include <gneiss/function/ecs/component.h>

namespace gneiss::client_scene {
bool register_previous_types(caors::meta::registry_builder& types) {
  using namespace caors::serialization;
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
  return true;
}
}
