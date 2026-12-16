// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <cstdint>

namespace gneiss {
/// 位置在块 1，第 i 级三角形索引在块 i+2。indices 为第 0 级数量。
struct mesh {
  std::uint32_t vertices{}, indices{};
};
/// 第 mip 级 RGBA8 使用块号 mip+1。
struct texture {
  std::uint32_t width{}, height{}, levels{};
};
}
