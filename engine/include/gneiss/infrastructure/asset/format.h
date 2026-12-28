// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <cstdint>

namespace gneiss::asset {
/// 记录编码与数据块语义。
enum class encoding { json, messagepack };
enum class semantic : std::uint32_t {
  record = 1,
  positions,
  indices,
  rgba8,
  pcm_s16,
  shader_library,
  positions_uv0,
  positions_uv0_normal,
  positions_uv0_normal_tangent,
  section_indices,
  positions_uv0_uv1,
  positions_uv0_normal_uv1,
  positions_uv0_normal_tangent_uv1
};
}
