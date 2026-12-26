// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/transform.h>
#include <gneiss/function/ecs/entity.h>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/resource/media/material.h>
#include <vector>

namespace gneiss::extract {
// 首槽及后续材质按图元顺序排列。逻辑层只保存资产身份，设备表示由渲染服务解析。
struct mesh_renderer {
  asset::ref<mesh> geometry;
  asset::ref<material> surface;
  std::vector<asset::ref<material>> additional_surfaces{};
};
struct mesh_pose {
  ecs::entity_id source;
  caors::mat4 world;
  mesh_renderer resources;
};
}
