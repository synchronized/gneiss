// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/transform.h>
#include <gneiss/function/ecs/entity.h>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/resource/media/material.h>

namespace gneiss::extract {
// 单材质槽网格。逻辑层只保存资产身份，设备表示由渲染服务解析。
struct mesh_renderer {
  asset::ref<mesh> geometry;
  asset::ref<material> surface;
};
struct mesh_pose {
  ecs::entity_id source;
  caors::mat4 world;
  mesh_renderer resources;
};
}
