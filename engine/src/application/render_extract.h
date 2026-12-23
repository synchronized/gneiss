// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/transform.h>
#include <gneiss/function/ecs/entity.h>
#include <optional>
#include <span>
#include <vector>

namespace gneiss {
class world_runtime;
namespace extract {
struct camera {
  float near_distance{0.1f}, far_distance{1000}, vertical_fov{1};
  std::optional<float> orthographic_height;
};
struct sun {
  float lux{1};
  caors::vec3 color{1, 1, 1};
};
struct mesh_pose {
  ecs::entity_id source;
  caors::mat4 world;
};
// 一次显式选择一个相机和方向光。所有值均独立于 ECS 借用和设备对象。
struct scene {
  camera projection;
  sun light;
  caors::vec3 eye, forward, up, direction;
  std::vector<mesh_pose> meshes;
};
// 仅在 Game 线程提交姿态后调用。选择中的实体失效、姿态未传播或借用未结束时整批拒绝。
std::optional<scene> read(world_runtime& world, ecs::entity_id observer, ecs::entity_id light,
                          std::span<const ecs::entity_id> meshes);
}
}
