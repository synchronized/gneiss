// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/application.hpp"
#include <atomic>
#include <bit>
#include <miniaudio.h>
namespace gneiss {
namespace {
constexpr std::uint32_t capacity = 1024;
std::atomic_uint64_t next_generation{1};
bool valid_gain(float value) { return value >= 0 && value <= 1; }
}
audio_context* application::audio(std::uint32_t rate) {
  if (!project() || rate < 8000 || rate > 192000)
    return nullptr;
  if (!audio_)
    audio_.reset(new audio_context(*project_, rate));
  return audio_->rate_ == rate ? audio_.get() : nullptr;
}
void audio_context::voice::cancel() noexcept {
  // 读取任务只持有快照和独立结果。丢弃唯一交付入口后，迟到的旧结果不能写入新的播放区间。
  if (read) {
    (void)read->request_cancel();
    read.reset();
  }
}
void audio_context::voice::reset() noexcept {
  cancel();
  source = {};
  world = nullptr;
  generation = 0;
  status = {};
  retiring = restart = false;
  observed = 0;
}
audio_context::voice* audio_context::find(voice_id id) noexcept {
  if (!id || id.slot >= pool_.size())
    return nullptr;
  auto& v = pool_[id.slot];
  v.sync();
  return !v.retiring && v.generation == id.generation ? &v : nullptr;
}
voice_id audio_context::play(clip source, world_runtime* world, bool loop, float gain) {
  if (closed_ || !source || source->rate != rate_ || !valid_gain(gain))
    return {};
  if (world && (std::none_of(project_.worlds_.begin(), project_.worlds_.end(),
                             [world](auto& w) { return &w == world; }) ||
                world->stopping()))
    return {};
  for (std::size_t i = 0; i < pool_.size(); ++i) {
    auto& v = pool_[i];
    v.sync();
    if (v.stream.active.load(std::memory_order_acquire))
      continue;
    if (v.generation && !v.retiring && !v.status.ended && !v.status.failure)
      continue;
    v.reset();
    v.source = std::move(source);
    v.loop = loop;
    v.gain = gain;
    v.world = world;
    v.generation = next_generation.fetch_add(1, std::memory_order_relaxed);
    v.arm();
    return {i, v.generation};
  }
  return {};
}
std::optional<voice_status> audio_context::status(voice_id id) noexcept {
  if (auto* v = find(id))
    return v->status;
  return {};
}
bool audio_context::pause(voice_id id, bool paused) noexcept {
  auto* v = find(id);
  if (!v || v->status.ended || v->status.failure)
    return false;
  if (!v->restart && !v->stream.submit({v->gain, paused}))
    return false;
  v->status.paused = paused;
  return true;
}
bool audio_context::volume(voice_id id, float gain) noexcept {
  auto* v = find(id);
  if (!v || !valid_gain(gain) || v->status.ended || v->status.failure)
    return false;
  if (!v->restart && !v->stream.submit({gain, v->status.paused}))
    return false;
  v->gain = gain;
  return true;
}
bool audio_context::stop(voice_id id) noexcept {
  auto* v = find(id);
  if (!v)
    return false;
  retire(*v);
  return true;
}
bool audio_context::seek(voice_id id, std::uint32_t frame) noexcept {
  auto* v = find(id);
  if (!v || !v->source || frame >= (*v->source)->frames || v->status.ended || v->status.failure)
    return false;
  v->cancel();
  v->restart = true;
  v->stream.stop = true;
  if (!device_)
    v->stream.render({});
  v->status.cursor = frame;
  v->status.buffered = 0;
  v->status.missing = 0;
  v->sync();
  return true;
}
void audio_context::close() noexcept {
  closed_ = true;
#ifdef GNEISS_AUDIO_DEVICE
  stop_device();
#endif
  for (auto& v : pool_)
    retire(v);
}
void audio_context::poll() {
  for (auto& v : pool_) {
    if (!v.generation)
      continue;
    if (v.retiring || (v.world && v.world->stopping())) {
      retire(v);
      continue;
    }
    v.sync();
    if (v.restart)
      continue;
    auto& s = v.status;
    if (s.ended || s.failure) {
      v.cancel();
      v.stream.stop = true;
      if (!device_)
        v.stream.render({});
      if (!v.stream.active.load(std::memory_order_acquire))
        v.source = {};
      continue;
    }
    if (v.read) {
      if (!v.read->ready())
        continue;
      auto done = std::move(*v.read).try_get();
      v.read.reset();
      if (!done || !*done) {
        s.failure = done ? done->error() : asset::error::cancelled;
        continue;
      }
      auto input = (**done).view();
      const auto stride = 2 * (*v.source)->channels;
      for (std::size_t offset = 0; offset < input.size(); offset += stride) {
        auto tail = (v.observed + s.buffered) % capacity;
        for (unsigned channel = 0; channel < 2; ++channel) {
          auto at = offset + ((*v.source)->channels == 1 ? 0 : channel * 2);
          auto bits = static_cast<std::uint16_t>(std::to_integer<unsigned>(input[at]) |
                                                 (std::to_integer<unsigned>(input[at + 1]) << 8));
          v.stream.samples[tail * 2 + channel] = std::bit_cast<std::int16_t>(bits) / 32768.f;
        }
        ++s.buffered;
      }
    }
    v.stream.written.store(v.observed + s.buffered, std::memory_order_release);
    if (s.paused || s.buffered == capacity)
      continue;
    // 短循环已完整驻留时直接复制周期，避免每个周期发起一次读取。
    if (v.loop && s.buffered >= (*v.source)->frames) {
      while (s.buffered < capacity) {
        auto from = (v.observed + s.buffered - (*v.source)->frames) % capacity;
        auto to = (v.observed + s.buffered) % capacity;
        v.stream.samples[to * 2] = v.stream.samples[from * 2];
        v.stream.samples[to * 2 + 1] = v.stream.samples[from * 2 + 1];
        ++s.buffered;
      }
      v.stream.written.store(v.observed + s.buffered, std::memory_order_release);
      continue;
    }
    auto first = s.cursor + s.buffered;
    if (!v.loop && first == (*v.source)->frames)
      continue;
    auto task = asset::read_pcm(project_.assets(), *v.source, first % (*v.source)->frames,
                                capacity - s.buffered);
    auto job = v.world ? v.world->spawn(std::move(task))
                       : project_.project_.spawn(std::move(task), project_.game_);
    if (job)
      v.read.emplace(std::move(*job));
    else
      s.failure = asset::error::busy;
  }
}
static_assert(std::atomic_uint::is_always_lock_free && std::atomic_bool::is_always_lock_free &&
              std::atomic_uint64_t::is_always_lock_free);
bool audio_context::channel::submit(command value) noexcept {
  auto pos = put.load(std::memory_order_relaxed);
  if (pos - take.load(std::memory_order_acquire) >= limit)
    return false;
  commands[pos % limit] = value;
  put.store(pos + 1, std::memory_order_release);
  return true;
}
void audio_context::channel::start(std::uint32_t frames, bool repeat, command initial) noexcept {
  remaining = frames;
  loop = repeat;
  current = initial;
  stop = false;
  put = 0;
  take = 0;
  written = 0;
  consumed = 0;
  missing = 0;
  active.store(true, std::memory_order_release);
}
void audio_context::channel::render(std::span<float> out) noexcept {
  if (!active.load(std::memory_order_acquire))
    return;
  if (stop.load(std::memory_order_acquire)) {
    active.store(false, std::memory_order_release);
    return;
  }
  // 每次只处理进入时已经发布的命令，避免生产者连续写入延长回调。
  auto end = put.load(std::memory_order_acquire);
  for (auto pos = take.load(std::memory_order_relaxed); pos != end; ++pos)
    current = commands[pos % limit];
  take.store(end, std::memory_order_release);
  if (current.paused)
    return;
  auto head = consumed.load(std::memory_order_relaxed);
  auto available = written.load(std::memory_order_acquire) - head;
  while (!out.empty() && available) {
    auto offset = head % capacity;
    auto n = static_cast<unsigned>(
        std::min<std::size_t>(out.size() / 2, std::min(available, capacity - offset)));
    (void)ma_mix_pcm_frames_f32(out.data(), samples.data() + offset * 2, n, 2, current.gain);
    out = out.subspan(n * 2);
    head += n;
    available -= n;
    if (!loop)
      remaining -= n;
  }
  consumed.store(head, std::memory_order_release);
  if (!loop && !remaining) {
    active.store(false, std::memory_order_release);
    return;
  }
  if (!out.empty())
    missing.fetch_add(out.size() / 2, std::memory_order_relaxed);
}
void audio_context::voice::arm() noexcept {
  observed = 0;
  restart = false;
  stream.start((*source)->frames - status.cursor, loop, {gain, status.paused});
}
void audio_context::voice::sync() noexcept {
  if (!source || retiring || status.failure || status.ended)
    return;
  bool running = stream.active.load(std::memory_order_acquire);
  if (restart) {
    if (!running)
      arm();
    return;
  }
  auto head = stream.consumed.load(std::memory_order_acquire);
  status.cursor += head - observed;
  observed = head;
  if (loop)
    status.cursor %= (*source)->frames;
  status.buffered = stream.written.load(std::memory_order_relaxed) - head;
  status.missing = stream.missing.load(std::memory_order_relaxed);
  status.ended = !running;
}
void audio_context::retire(voice& v) noexcept {
  v.cancel();
  v.retiring = true;
  v.stream.stop = true;
  if (!device_)
    v.stream.render({});
  if (!v.stream.active.load(std::memory_order_acquire))
    v.reset();
}
void audio_context::render(std::span<float> stereo) noexcept {
  std::fill(stereo.begin(), stereo.end(), 0.f);
  for (auto& v : pool_)
    v.stream.render(stereo);
  for (auto& value : stereo)
    value = std::clamp(value, -1.f, 1.f);
}
bool audio_context::mix(std::span<float> stereo) noexcept {
  if (closed_ || device_ || stereo.size() % 2)
    return false;
  for (auto& v : pool_)
    if (v.world && v.world->stopping())
      retire(v);
  render(stereo);
  return true;
}
#ifdef GNEISS_AUDIO_DEVICE
struct audio_context::device {
  ma_context context{};
  ma_device output{};
};
void audio_context::release_device::operator()(device* value) const noexcept {
  ma_device_uninit(&value->output);
  ma_context_uninit(&value->context);
  delete value;
}
bool audio_context::start_device(bool silent_test) {
  if (closed_ || device_)
    return false;
  auto candidate = std::make_unique<device>();
  ma_backend backend = ma_backend_null;
  auto& context = candidate->context;
  if (ma_context_init(silent_test ? &backend : nullptr, silent_test ? 1 : 0, nullptr, &context) !=
      MA_SUCCESS)
    return false;
  ma_device_config config = ma_device_config_init(ma_device_type_playback);
  config.playback.format = ma_format_f32;
  config.playback.channels = 2;
  config.sampleRate = rate_;
  config.periodSizeInFrames = 256;
  config.pUserData = this;
  config.dataCallback = [](ma_device* driver, void* output, const void*, ma_uint32 n) {
    static_cast<audio_context*>(driver->pUserData)
        ->render({static_cast<float*>(output), static_cast<std::size_t>(n) * 2});
  };
  if ((!silent_test && context.backend == ma_backend_null) ||
      ma_device_init(&context, &config, &candidate->output) != MA_SUCCESS) {
    ma_context_uninit(&context);
    return false;
  }
  device_.reset(candidate.release());
  if (ma_device_start(&device_->output) != MA_SUCCESS) {
    stop_device();
    return false;
  }
  return true;
}
void audio_context::stop_device() noexcept {
  // uninit 完成后控制端重新取得唯一消费权，无需下一次设备回调。
  device_.reset();
  for (auto& v : pool_)
    v.stream.render({});
}
#else
void audio_context::release_device::operator()(device*) const noexcept {}
#endif
}
