// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/integration/math_type_declaration.h>
#include <gneiss/function/ecs/component.h>
#include <gneiss/resource/scene/graph.h>
namespace gneiss {
bool register_scene_components(caors::meta::registry_builder& types) {
  return scene::register_transforms(types, ecs::component_adapter::describe<caors::transform>(
                                               ecs::component_role::authoring, true));
}
}
