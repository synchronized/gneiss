// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <array>
#include <cstdint>
#include <gneiss/engine/asset/types/material_parameters.hpp>
#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/math/types.hpp>
#include <gneiss/engine/resource/export.hpp>
#include <gneiss/engine/resource/texture/texture_description.hpp>
#include <string>
#include <string_view>

namespace gneiss {
/** 纯 CPU 材质描述；纹理依赖使用 URI，不包含资源句柄。 */
struct material_description final {
  inline static constexpr std::string_view type_name = "material_description";
  inline static constexpr gneiss::guid type_guid{
      gneiss::guid::literal("cc6df631-2727-40dc-a3ad-fce9a57d4909")};
  material_parameters parameters;
  std::array<std::string, 5> texture_uris;
};
/** 材质参数的领域约束，供文件、编辑提交和渲染资源采用复用。 */
[[nodiscard]] GNEISS_RESOURCE_API serialization::diagnostic
validate_material_parameters(const material_parameters&);
[[nodiscard]] GNEISS_RESOURCE_API serialization::diagnostic
validate_material_description(const material_description&);
}
