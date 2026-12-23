// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_extract.h"
#include <caors/meta/registry_builder.h>

namespace gneiss::client_scene {
// 客户端项目的作者数据。每个模型有一份内嵌标准表面，设备对象由渲染服务持有。
struct model {
  asset::ref<mesh> geometry;
  caors::vec3 color;
  float metallic, roughness, spin;
};
bool register_types(caors::meta::registry_builder&);
}
