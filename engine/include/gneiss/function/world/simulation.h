// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <chrono>
#include <cmath>
#include <cstdint>

namespace gneiss {
/// 固定步时钟配置。所有时间量均以秒计。
struct simulation_config {
  using seconds = std::chrono::duration<double>;
  seconds fixed_delta{1.0 / 60.0};
  seconds max_frame_delta{0.25};
  std::uint32_t max_fixed_steps{4};
  bool retain_backlog{false};
  [[nodiscard]] bool valid() const noexcept {
    return std::isfinite(fixed_delta.count()) && fixed_delta.count() > 0 &&
           std::isfinite(max_frame_delta.count()) && max_frame_delta.count() > 0 &&
           max_fixed_steps > 0;
  }
};

struct simulation_frame {
  std::uint64_t previous_tick{};
  std::uint32_t steps{};
  std::uint64_t dropped_steps{};
  double alpha{};
};
}
