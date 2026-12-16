// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "resource/residency.hpp"
#include <array>
namespace gneiss {
class world_runtime;
class project_host;
class application;
// 仅宿主线程串行访问。句柄不拥有播放，失效后不能控制复用槽位。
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
class offline_audio final {
  friend class application;
  using clip = asset::snapshot<audio_clip>;
  struct voice {
    std::uint64_t generation{};
    world_runtime* world{};
    std::optional<clip> source;
    voice_status status;
    float gain{};
    bool loop{};
    std::uint32_t head{};
    std::array<float, 2048> samples{};
    std::optional<caors::join_handle<asset::result<asset::chunk>>> read;
    void cancel() noexcept;
    void reset() noexcept;
  };
  project_host& project_;
  std::uint32_t rate_;
  std::array<voice, 16> pool_{};
  bool closed_{};
  offline_audio(project_host& project, std::uint32_t rate) : project_(project), rate_(rate) {}
  voice* find(voice_id id) noexcept;
  void poll();
  void close() noexcept;

public:
  offline_audio(const offline_audio&) = delete;
  offline_audio& operator=(const offline_audio&) = delete;
  // 空 World 表示全局播放。拒绝时返回空句柄。接纳后由宿主 poll 预填数据。
  [[nodiscard]] voice_id play(clip source, world_runtime* world = nullptr, bool loop = false,
                              float gain = 1);
  [[nodiscard]] std::optional<voice_status> status(voice_id id) noexcept;
  bool pause(voice_id id, bool paused) noexcept;
  bool volume(voice_id id, float gain) noexcept;
  bool seek(voice_id id, std::uint32_t frame) noexcept;
  bool stop(voice_id id) noexcept;
  // 覆盖输出为交错立体声浮点样本。只消费已准备帧，不发起读取。
  [[nodiscard]] bool mix(std::span<float> stereo) noexcept;
};
}
