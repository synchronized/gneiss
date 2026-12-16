// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <gneiss/infrastructure/asset/policy.hpp>
#include <optional>

namespace gneiss {
/// 单次播放的身份与可查询状态。
// 控制接口仅由宿主线程串行访问。句柄不拥有播放，失效后不能控制复用槽位。
struct voice_id {
  std::size_t slot{};
  std::uint64_t generation{};
  explicit operator bool() const noexcept { return generation != 0; }
};
struct voice_status {
  std::uint32_t cursor{}, buffered{};
  std::uint64_t missing{};
  bool paused{}, ended{};
  std::optional<asset::error> failure{};
};
// 固定内建总线，枚举值只用于运行时路由。
enum class audio_bus : unsigned { master, music, sfx, voice, ui };
struct audio_pose {
  // 右手系，米和米每秒。朝向与上方不能共线。
  std::array<float, 3> position{}, velocity{}, forward{0, 0, -1}, up{0, 1, 0};
};
struct emitter_pose {
  audio_pose transform;
  float inner{6.283185f}, outer{6.283185f}, outer_gain{1};
};
}
