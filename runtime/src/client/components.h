// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_extract.h"
#include <caors/meta/registry_builder.h>

namespace gneiss::client_scene {
struct rotation_speed {
  float spin{};
};
struct environment {
  asset::ref<texture> faces;
};
bool register_types(caors::meta::registry_builder&);
}
