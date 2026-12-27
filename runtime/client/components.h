// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_extract.h"
#include <caors/meta/registry_builder.h>
#include <vector>

namespace gneiss::client_scene {
struct rotation_speed {
  float spin{};
};
// 仅供读取旧版客户端场景。
struct mesh_instance {
  asset::ref<mesh> geometry;
  asset::ref<material> surface;
  float spin;
  std::vector<asset::ref<material>> additional_surfaces{};
};
struct environment {
  asset::ref<texture> faces;
};
// 兼容先前使用内嵌表面的模型。
struct model {
  asset::ref<mesh> geometry;
  caors::vec3 color;
  float metallic, roughness, spin;
};
bool register_types(caors::meta::registry_builder&);
}
