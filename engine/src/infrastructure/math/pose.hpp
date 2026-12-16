// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/transform.h>
#include <cmath>

namespace gneiss {
inline bool valid_pose(const caors::transform& v) {
  auto norm = glm::dot(v.rotation, v.rotation);
  if (!std::isfinite(norm) || std::abs(norm - 1.f) > 1e-4f)
    return false;
  for (int i = 0; i < 3; ++i)
    if (!std::isfinite(v.translation[i]) || !std::isfinite(v.scale[i]))
      return false;
  return true;
}
}
