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
offline_audio* application::audio(std::uint32_t rate) {
  if (!project() || rate < 8000 || rate > 192000)
    return nullptr;
  if (!audio_)
    audio_.reset(new offline_audio(*project_, rate));
  return audio_->rate_ == rate ? audio_.get() : nullptr;
}
void offline_audio::voice::cancel() noexcept {
  // 读取任务只持有快照和独立结果。丢弃唯一交付入口后，迟到的旧结果不能写入新的播放区间。
  if (read) {
    (void)read->request_cancel();
    read.reset();
  }
}
void offline_audio::voice::reset() noexcept {
  cancel();
  source = {};
  world = nullptr;
  generation = 0;
  status = {};
  head = 0;
}
offline_audio::voice* offline_audio::find(voice_id id) noexcept {
  if (!id || id.slot >= pool_.size())
    return nullptr;
  auto& v = pool_[id.slot];
  return v.generation == id.generation ? &v : nullptr;
}
voice_id offline_audio::play(clip source, world_runtime* world, bool loop, float gain) {
  if (closed_ || !source || source->rate != rate_ || !valid_gain(gain))
    return {};
  if (world && (std::none_of(project_.worlds_.begin(), project_.worlds_.end(),
                             [world](auto& w) { return &w == world; }) ||
                world->stopping()))
    return {};
  for (std::size_t i = 0; i < pool_.size(); ++i) {
    auto& v = pool_[i];
    if (v.generation && !v.status.ended && !v.status.failure)
      continue;
    v.reset();
    v.source = std::move(source);
    v.loop = loop;
    v.gain = gain;
    v.world = world;
    v.generation = next_generation.fetch_add(1, std::memory_order_relaxed);
    return {i, v.generation};
  }
  return {};
}
std::optional<voice_status> offline_audio::status(voice_id id) noexcept {
  if (auto* v = find(id))
    return v->status;
  return {};
}
bool offline_audio::pause(voice_id id, bool paused) noexcept {
  auto* v = find(id);
  if (!v || v->status.ended || v->status.failure)
    return false;
  v->status.paused = paused;
  return true;
}
bool offline_audio::volume(voice_id id, float gain) noexcept {
  auto* v = find(id);
  if (!v || !valid_gain(gain) || v->status.ended || v->status.failure)
    return false;
  v->gain = gain;
  return true;
}
bool offline_audio::stop(voice_id id) noexcept {
  auto* v = find(id);
  if (!v)
    return false;
  v->reset();
  return true;
}
bool offline_audio::seek(voice_id id, std::uint32_t frame) noexcept {
  auto* v = find(id);
  if (!v || !v->source || frame >= (*v->source)->frames || v->status.ended || v->status.failure)
    return false;
  v->cancel();
  v->head = 0;
  v->status.cursor = frame;
  v->status.buffered = 0;
  return true;
}
void offline_audio::close() noexcept {
  closed_ = true;
  for (auto& v : pool_)
    v.reset();
}
void offline_audio::poll() {
  for (auto& v : pool_) {
    if (!v.generation)
      continue;
    if (v.world && v.world->stopping()) {
      v.reset();
      continue;
    }
    auto& s = v.status;
    if (s.ended || s.failure) {
      v.cancel();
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
        auto tail = (v.head + s.buffered) % capacity;
        for (unsigned channel = 0; channel < 2; ++channel) {
          auto at = offset + ((*v.source)->channels == 1 ? 0 : channel * 2);
          auto bits = static_cast<std::uint16_t>(std::to_integer<unsigned>(input[at]) |
                                                 (std::to_integer<unsigned>(input[at + 1]) << 8));
          v.samples[tail * 2 + channel] = std::bit_cast<std::int16_t>(bits) / 32768.f;
        }
        ++s.buffered;
      }
    }
    if (s.paused || s.buffered == capacity)
      continue;
    // 短循环已完整驻留时直接复制周期，避免每个周期发起一次读取。
    if (v.loop && s.buffered >= (*v.source)->frames) {
      while (s.buffered < capacity) {
        auto from = (v.head + s.buffered - (*v.source)->frames) % capacity;
        auto to = (v.head + s.buffered) % capacity;
        v.samples[to * 2] = v.samples[from * 2];
        v.samples[to * 2 + 1] = v.samples[from * 2 + 1];
        ++s.buffered;
      }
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
bool offline_audio::mix(std::span<float> stereo) noexcept {
  if (closed_ || stereo.size() % 2)
    return false;
  std::fill(stereo.begin(), stereo.end(), 0.f);
  for (auto& v : pool_) {
    auto& s = v.status;
    if (!v.source || s.ended || s.failure || s.paused || (v.world && v.world->stopping()))
      continue;
    auto out = stereo;
    while (!out.empty() && s.buffered) {
      auto n = static_cast<std::uint32_t>(
          std::min<std::size_t>(out.size() / 2, std::min(capacity - v.head, s.buffered)));
      (void)ma_mix_pcm_frames_f32(out.data(), v.samples.data() + v.head * 2, n, 2, v.gain);
      out = out.subspan(n * 2);
      v.head = (v.head + n) % capacity;
      s.buffered -= n;
      s.cursor += n;
      if (v.loop)
        s.cursor %= (*v.source)->frames;
      else if (s.cursor == (*v.source)->frames) {
        s.ended = true;
        break;
      }
    }
    if (!s.ended)
      s.missing += out.size() / 2;
  }
  for (auto& value : stereo)
    value = std::clamp(value, -1.f, 1.f);
  return true;
}
}
