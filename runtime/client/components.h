// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_extract.h"
#include <caors/meta/registry_builder.h>

namespace gneiss::client_scene {
struct mesh_instance {
  asset::ref<mesh> geometry;
  asset::ref<material> surface;
  float spin;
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
