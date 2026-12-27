// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/integration/math_type_declaration.h>
#include <gneiss/function/scene/mesh_renderer.h>
#include <gneiss/resource/scene/graph.h>
namespace gneiss {
bool register_scene_components(caors::meta::registry_builder& types) {
  if (types.type<mesh_renderer>(mesh_renderer_description::component_type)
          .capability<scene::preparation>({scene::preparation::describe<mesh_renderer>()})
          .capability<ecs::component>({ecs::component_adapter::describe<mesh_renderer>(
              ecs::component_role::authoring, true)})
          .commit()
          .failed())
    return false;
  return scene::register_transforms(types, ecs::component_adapter::describe<caors::transform>(
                                               ecs::component_role::authoring, true));
}
}
