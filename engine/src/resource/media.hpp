// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "resource/reflection/generation.hpp"
#include <caors/meta/registry_builder.h>
namespace gneiss {
// 仅保存布局。位置和三角形索引分别在块 1 和 2，每级 RGBA8 使用块号 mip + 1。
struct mesh {
  std::uint32_t vertices{}, indices{};
};
struct texture {
  std::uint32_t width{}, height{}, levels{};
};
[[nodiscard]] bool register_media(caors::meta::registry_builder& types);
}
