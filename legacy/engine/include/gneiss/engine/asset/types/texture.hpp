// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>
namespace gneiss {
struct texture_mip final {
  std::uint32_t width{};
  std::uint32_t height{};
  std::vector<std::byte> pixels;
};

enum class texture_transfer : std::uint8_t { linear, srgb };
namespace asset {
/** CPU RGBA8 纹理及其各级像素。未确定传递函数时 transfer 为空。 */
struct texture {
  std::optional<texture_transfer> transfer;
  std::vector<texture_mip> levels;
};
}
}
