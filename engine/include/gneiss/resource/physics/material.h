// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

namespace gneiss {
/// 物理材质参数。密度单位为千克每立方米。
struct physics_material {
  float friction{0.5f};
  float restitution{};
  float density{1000.f};
};
}
