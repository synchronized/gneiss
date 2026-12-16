// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "resource/residency.hpp"
#include <array>
#include <atomic>
namespace gneiss {
class world_runtime;
class project_host;
class application;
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
class audio_context final {
  friend class application;
  using clip = asset::snapshot<audio_clip>;
  // 控制端唯一生产，混音端唯一消费。active 的释放写是访问权交接点。
  struct channel {
    struct command {
      float gain;
      bool paused;
    };
    static constexpr unsigned limit = 16;
    std::array<command, limit> commands{};
    std::atomic_uint put{}, take{};
    std::atomic_bool active{}, stop{};
    // 单调帧号按无符号回绕。写端发布 PCM，读端归还空间。
    std::atomic_uint written{}, consumed{};
    std::atomic_uint64_t missing{};
    std::array<float, 2048> samples{};
    command current{};
    std::uint32_t remaining{};
    bool loop{};
    bool submit(command value) noexcept;
    void start(std::uint32_t frames, bool repeat, command initial) noexcept;
    void render(std::span<float> output) noexcept;
  };
  struct voice {
    std::uint64_t generation{};
    world_runtime* world{};
    std::optional<clip> source;
    voice_status status;
    float gain{};
    bool loop{};
    channel stream;
    std::uint32_t observed{};
    bool retiring{}, restart{};
    void sync() noexcept;
    void arm() noexcept;
    std::optional<caors::join_handle<asset::result<asset::chunk>>> read;
    void cancel() noexcept;
    void reset() noexcept;
  };
  project_host& project_;
  std::uint32_t rate_;
  std::array<voice, 16> pool_{};
  bool closed_{};
  struct device;
  struct release_device {
    void operator()(device*) const noexcept;
  };
  std::unique_ptr<device, release_device> device_;
  void render(std::span<float> stereo) noexcept;
  void retire(voice& v) noexcept;
  audio_context(project_host& project, std::uint32_t rate) : project_(project), rate_(rate) {}
  voice* find(voice_id id) noexcept;
  void poll();
  void close() noexcept;

public:
  audio_context(const audio_context&) = delete;
  audio_context& operator=(const audio_context&) = delete;
  // 空 World 表示全局播放。拒绝时返回空句柄。接纳后由宿主 poll 预填数据。
  [[nodiscard]] voice_id play(clip source, world_runtime* world = nullptr, bool loop = false,
                              float gain = 1);
  [[nodiscard]] std::optional<voice_status> status(voice_id id) noexcept;
  bool pause(voice_id id, bool paused) noexcept;
  bool volume(voice_id id, float gain) noexcept;
  bool seek(voice_id id, std::uint32_t frame) noexcept;
  bool stop(voice_id id) noexcept;
#ifdef GNEISS_AUDIO_DEVICE
  // 默认拒绝静默后端。测试模式显式选择 miniaudio 空设备并运行真实回调线程。
  [[nodiscard]] bool start_device(bool silent_test = false);
  void stop_device() noexcept;
#endif
  // 覆盖输出为交错立体声浮点样本。只消费已准备帧，不发起读取。
  [[nodiscard]] bool mix(std::span<float> stereo) noexcept;
};
}
