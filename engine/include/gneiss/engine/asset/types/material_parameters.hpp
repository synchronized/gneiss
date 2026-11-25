// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <array>
#include <gneiss/engine/asset/types/texture_sampling.hpp>
#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/math/types.hpp>
#include <string_view>
namespace gneiss {
/** 材质纯值语义；资产与渲染共用，不持有资源或后端对象。 */
enum class material_alpha_mode : std::uint32_t { opaque, mask, blend };

/** 描述数据和运行期资源共用的材质参数；不包含纹理 URI 或 RID。 */
struct material_parameters {
  static constexpr std::string_view type_name = "material_parameters";
  static constexpr guid type_guid = guid::literal("f9f14c75-5ed5-457f-b09d-9411dc9a473c");
  math::vector4 color{1.0F, 1.0F, 1.0F, 1.0F};
  float metallic{};
  float roughness{1.0F};
  float normal_scale{1.0F};
  float occlusion_strength{1.0F};
  math::vector3 emissive{};
  material_alpha_mode alpha_mode{material_alpha_mode::opaque};
  bool double_sided{};
  float alpha_cutoff{0.5F};
  std::array<texture_sampling, 5> sampling{};
};

}
