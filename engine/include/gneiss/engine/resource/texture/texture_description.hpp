// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <cstdint>
#include <gneiss/engine/asset/types/texture_sampling.hpp>
#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/serialization/diagnostic.hpp>
#include <gneiss/engine/resource/export.hpp>
#include <string>
#include <string_view>

namespace gneiss {
/** 逻辑像素描述；压缩容器的实际 GPU 格式仍由所选变体描述。 */
enum class texture_format : std::uint32_t { rgba8_unorm = 1 };
enum class texture_color_space : std::uint32_t { linear = 1, srgb = 2 };
/** 文件描述的运行时视图；尺寸和 mip 布局由负载容器负责，不重复存储。 */
enum class texture_usage : std::uint32_t { default_usage, normal };
struct texture_description final {
  static constexpr std::string_view type_name = "texture_description";
  static constexpr guid type_guid = guid::literal("9405a373-53f4-43cc-94a5-64aed39e10cd");
  std::string uri;
  texture_color_space color_space{};
  texture_usage usage{};
};
/** 文件读写及原生采用前的领域校验；不修改输入。 */
[[nodiscard]] GNEISS_RESOURCE_API serialization::diagnostic
validate_texture_description(const texture_description&);
} // namespace gneiss
