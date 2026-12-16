// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <cstdint>
namespace gneiss {
/// 交错小端 PCM16。每个块包含完整帧，末块可以较短。
struct audio_clip {
  std::uint32_t rate{}, channels{}, frames{};
  [[nodiscard]] std::uint32_t block_frames() const noexcept {
    auto n = frames / 16 + (frames % 16 != 0);
    return n < 16384 ? 16384 : n;
  }
};
}
