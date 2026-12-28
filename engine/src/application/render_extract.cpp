// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "render_extract.h"
#include <gneiss/function/ecs/scheduler.h>
#include <gneiss/function/scene/mesh_renderer.h>
#include <gneiss/function/world/world.h>
#include <set>

namespace gneiss::extract {
std::optional<scene> read(world& world, ecs::entity_id observer, ecs::entity_id light,
                          std::span<const ecs::entity_id> meshes) {
  auto& data = world.entities();
  if (!data.at_structural_boundary() || world.stopping() || world.faulted() ||
      world.systems().last_failure() != ecs::failure::none)
    return {};
  auto eye = data.matrix(observer);
  auto lamp = data.matrix(light);
  scene out{};
  if (!eye || !lamp ||
      !data.inspect<camera>(observer, [&](const camera& v) { out.projection = v; }) ||
      !data.inspect<sun>(light, [&](const sun& v) { out.light = v; }))
    return {};
  out.eye = caors::vec3((*eye)[3]);
  out.forward = -caors::vec3((*eye)[2]);
  out.up = caors::vec3((*eye)[1]);
  out.direction = -caors::vec3((*lamp)[2]);
  auto normalize = [](caors::vec3& axis) {
    auto length = glm::length(axis);
    if (!std::isfinite(length) || length <= 0)
      return false;
    axis /= length;
    return true;
  };
  if (!normalize(out.forward) || !normalize(out.up) || !normalize(out.direction) ||
      glm::length(glm::cross(out.forward, out.up)) <= 1e-6f)
    return {};
  std::set<ecs::entity_id> seen;
  out.meshes.reserve(meshes.size());
  for (auto id : meshes) {
    auto pose = data.matrix(id);
    if (!pose || !seen.insert(id).second)
      return {};
    mesh_renderer_description refs;
    std::shared_ptr<const mesh_renderer::slot_values> overrides;
    auto renderer = data.version<mesh_renderer>(id);
    if (renderer) {
      if (!data.inspect<mesh_renderer>(id, [&](const auto& value) {
            overrides = value.overrides;
            refs = ecs::component_traits<mesh_renderer>::capture(value);
          }))
        return {};
    } else {
      renderer = data.version<mesh_renderer_description>(id);
      if (!renderer ||
          !data.inspect<mesh_renderer_description>(id, [&](const auto& value) { refs = value; }))
        return {};
    }
    if (refs.geometry.empty() || refs.surface.empty()) {
      return {};
    }
    out.meshes.push_back({id, *pose, std::move(refs), *renderer, std::move(overrides)});
  }
  return out;
}
}
