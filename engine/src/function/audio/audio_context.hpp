// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "resource/audio/pcm.hpp"
#include <array>
#include <atomic>
#include <caors/core/unique_function.h>
#include <map>
#include <utility>
namespace gneiss {
class world_runtime;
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
class audio_context final {
  friend class application;
  using membership = caors::unique_function<bool(const world_runtime&)>;
  static constexpr std::uint32_t capacity = 1024;
  using clip = asset::snapshot<audio_clip>;
  static constexpr unsigned bus_count = 5, quantum = 128;
  using buses = std::array<std::array<float, quantum * 2>, bus_count>;
  struct bus_state {
    unsigned parent{};
    float level{1}, target{1};
    unsigned remaining{};
    bool muted{};
  };
  struct bus_update {
    enum class action { link, gain, mute } operation;
    unsigned bus, argument;
    float value{};
  };
  struct bus_mixer {
    std::array<bus_update, 32> queue{};
    std::atomic_uint put{}, take{};
    std::array<bus_state, bus_count> state{};
    std::array<unsigned, bus_count> parents{};
    bool submit(bus_update update) noexcept;
    void apply() noexcept;
    void sum(buses& input, std::span<float> out) noexcept;
  } mixer_;
  std::map<world_runtime*, audio_pose> listeners_;
  // 控制端唯一生产，混音端唯一消费。active 的释放写是访问权交接点。
  struct channel {
    struct command {
      float gain{1};
      bool paused{};
      unsigned bus{2};
      std::uint64_t step{1}, denominator{1};
      float left{1}, right{1};
      bool spatial{};
    };
    static constexpr unsigned limit = 16;
    std::array<command, limit> commands{};
    std::atomic_uint put{}, take{};
    std::atomic_bool active{}, stop{};
    // 单调帧号按无符号回绕。写端发布 PCM，读端归还空间。
    std::atomic_uint written{}, consumed{};
    std::atomic_uint64_t missing{};
    std::array<float, capacity * 2> samples{};
    command current{};
    std::uint64_t fraction{};
    std::uint32_t remaining{};
    bool loop{};
    bool submit(command value) noexcept;
    void start(std::uint32_t frames, bool repeat, command initial) noexcept;
    bool has_space() const noexcept;
    void render(buses* output = nullptr, unsigned frames = 0) noexcept;
  };
  struct voice {
    std::uint64_t generation{};
    world_runtime* world{};
    std::optional<clip> source;
    voice_status status;
    channel::command desired{};
    float pitch{1};
    std::optional<emitter_pose> emitter;
    bool change(channel::command next) noexcept;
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
  asset::manager& assets_;
  caors::scope& tasks_;
  caors::executor_ref game_;
  membership owns_;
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
  audio_context(asset::manager& assets, caors::scope& tasks, caors::executor_ref game,
                membership owns, std::uint32_t rate)
      : assets_(assets), tasks_(tasks), game_(game), owns_(std::move(owns)), rate_(rate) {}
  bool project_sound(const voice& v, channel::command& next, const emitter_pose* emitter,
                     const audio_pose* listener, float pitch) const noexcept;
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
  bool pitch(voice_id id, float factor) noexcept;
  bool route(voice_id id, audio_bus bus) noexcept;
  bool connect(audio_bus child, audio_bus parent) noexcept;
  bool bus_volume(audio_bus bus, float target, std::uint32_t frames = 0) noexcept;
  bool mute(audio_bus bus, bool muted) noexcept;
  // 每个 World 只有一个活动监听位姿。传空发声体恢复非空间播放。
  bool listener(world_runtime& world, const audio_pose& pose);
  bool emitter(voice_id id, std::optional<emitter_pose> pose) noexcept;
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
