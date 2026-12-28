// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/transform.h>
#include <gneiss/function/ecs/entity.h>
#include <gneiss/resource/media/mesh_renderer_description.h>
#include <gneiss/resource/media/residency.h>

namespace gneiss::extract {
struct mesh_pose {
  ecs::entity_id source;
  caors::mat4 world;
  mesh_renderer_description resources;
  ecs::stamp renderer{};
  std::shared_ptr<const std::map<std::size_t, asset::material_overrides>> overrides{};
};
}
