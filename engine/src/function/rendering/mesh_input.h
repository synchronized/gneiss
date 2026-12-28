// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/transform.h>
#include <gneiss/function/ecs/entity.h>
#include <gneiss/resource/media/mesh_renderer_description.h>

namespace gneiss::extract {
struct mesh_pose {
  ecs::entity_id source;
  caors::mat4 world;
  mesh_renderer_description resources;
  ecs::stamp renderer{};
};
}
