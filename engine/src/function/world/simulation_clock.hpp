// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#ifndef GNEISS_FUNCTION_WORLD_SIMULATION_CLOCK_HPP_
#define GNEISS_FUNCTION_WORLD_SIMULATION_CLOCK_HPP_

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace gneiss {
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

// 由单个 World 在宿主更新开始时推进。只接受已测得的帧间隔，不读取真实时钟。
class simulation_clock {
public:
  using seconds = simulation_config::seconds;
  explicit simulation_clock(simulation_config config = {}) : config_(config) {}

  void set_paused(bool paused) noexcept { paused_ = paused; }
  [[nodiscard]] std::uint64_t tick_index() const noexcept { return tick_; }
  [[nodiscard]] seconds elapsed() const noexcept { return config_.fixed_delta * tick_; }

  // 返回本帧要执行的连续步区间。无效输入或超出计数范围时不改变时钟。
  [[nodiscard]] std::optional<simulation_frame> advance(seconds delta,
                                                        double scale = 1.0) noexcept {
    if (!std::isfinite(delta.count()) || delta.count() < 0 || !std::isfinite(scale) || scale < 0 ||
        !config_.valid()) {
      return std::nullopt;
    }
    if (paused_ || scale == 0) {
      return simulation_frame{tick_, 0, 0, std::min(pending_, 1.0)};
    }
    // 以固定步为单位保留余量。超过 double 的连续整数范围时无法可靠地区分相邻步。
    const double total =
        pending_ + (std::min(delta, config_.max_frame_delta) / config_.fixed_delta) * scale;
    if (!std::isfinite(total) || total >= 0x1p53)
      return std::nullopt;
    const auto whole = static_cast<std::uint64_t>(total);
    const auto steps =
        static_cast<std::uint32_t>(std::min<std::uint64_t>(whole, config_.max_fixed_steps));
    if (steps > std::numeric_limits<std::uint64_t>::max() - tick_)
      return std::nullopt;
    const auto dropped = config_.retain_backlog ? 0 : whole - steps;
    pending_ = total - static_cast<double>(steps + dropped);
    const simulation_frame frame{tick_, steps, dropped, std::min(pending_, 1.0)};
    tick_ += steps;
    return frame;
  }

private:
  simulation_config config_;
  std::uint64_t tick_{};
  double pending_{};
  bool paused_{};
};
} // namespace gneiss

#endif
