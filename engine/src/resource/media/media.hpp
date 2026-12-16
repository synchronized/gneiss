// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "infrastructure/reflection/generation.hpp"
#include <caors/meta/registry_builder.h>
namespace gneiss {
// 仅保存布局。位置在块 1，第 i 级三角形索引在块 i+2，indices 为第 0 级数量，每级 RGBA8 使用块号 mip
// + 1。
struct mesh {
  std::uint32_t vertices{}, indices{};
};
// 交错小端 PCM16。每个块包含完整帧，末块可以较短。
struct audio_clip {
  std::uint32_t rate{}, channels{}, frames{};
  [[nodiscard]] std::uint32_t block_frames() const noexcept {
    auto n = frames / 16 + (frames % 16 != 0);
    return n < 16384 ? 16384 : n;
  }
};
struct texture {
  std::uint32_t width{}, height{}, levels{};
};
[[nodiscard]] bool register_media(caors::meta::registry_builder& types);
}
