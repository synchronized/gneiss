// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <cmath>
#include <gneiss/function/audio/audio_context.h>
#include <miniaudio.h>

namespace gneiss {
// 输出端只消费控制端已发布的命令和 PCM，不进入 World 或资产加载路径。
void audio_context::bus_mixer::apply() noexcept {
  auto end = put.load(std::memory_order_acquire);
  for (auto i = take.load(std::memory_order_relaxed); i != end; ++i) {
    auto& update = queue[i % queue.size()];
    auto& b = state[update.bus];
    switch (update.operation) {
    case bus_update::action::link:
      b.parent = update.argument;
      break;
    case bus_update::action::mute:
      b.muted = update.argument != 0;
      break;
    case bus_update::action::gain:
      b.target = update.value;
      b.remaining = update.argument;
      if (!b.remaining)
        b.level = b.target;
      break;
    }
  }
  take.store(end, std::memory_order_release);
}
void audio_context::bus_mixer::sum(buses& input, std::span<float> out) noexcept {
  // 子总线先合入父总线，静音时仍推进渐变。只在主输出限幅。
  std::array<unsigned, bus_count> children{};
  for (unsigned i = 1; i < bus_count; ++i)
    ++children[state[i].parent];
  for (unsigned n = 0; n < bus_count; ++n) {
    unsigned i = 0;
    while (i < bus_count && children[i])
      ++i;
    if (i == bus_count) {
      std::fill(out.begin(), out.end(), 0.f);
      return;
    }
    auto& b = state[i];
    auto& data = input[i];
    for (std::size_t j = 0; j < out.size(); j += 2) {
      if (b.remaining) {
        b.level += (b.target - b.level) / static_cast<float>(b.remaining);
        if (!--b.remaining)
          b.level = b.target;
      }
      auto gain = b.muted ? 0.f : b.level;
      data[j] *= gain;
      data[j + 1] *= gain;
    }
    if (!i) {
      for (std::size_t j = 0; j < out.size(); ++j)
        out[j] = std::clamp(data[j], -1.f, 1.f);
      return;
    }
    (void)ma_mix_pcm_frames_f32(input[b.parent].data(), data.data(), out.size() / 2, 2, 1.f);
    --children[b.parent];
    children[i] = bus_count;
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
  fraction = 0;
  stop = false;
  put = 0;
  take = 0;
  written = 0;
  consumed = 0;
  missing = 0;
  active.store(true, std::memory_order_release);
}
void audio_context::channel::render(buses* output, unsigned frames) noexcept {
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
  if (current.paused || !output)
    return;
  auto out = std::span{(*output)[current.bus]}.first(frames * 2);
  auto head = consumed.load(std::memory_order_relaxed);
  auto available = written.load(std::memory_order_acquire) - head;
  while (!out.empty() && available) {
    auto offset = head % capacity;
    if (current.step != current.denominator || fraction != 0 || current.spatial) {
      // 分数相位只在输出成功后推进，跨块插值必须等下一源帧到达。
      auto phase = fraction + current.step;
      auto used = static_cast<unsigned>(phase / current.denominator);
      bool tail = !loop && available == remaining;
      if (!tail && (used > available || (fraction > 0 && available < 2)))
        break;
      auto next = available > 1 ? (offset + 1) % capacity : offset;
      auto sample = [&](unsigned side) {
        return std::lerp(samples[offset * 2 + side], samples[next * 2 + side],
                         static_cast<float>(fraction) / static_cast<float>(current.denominator));
      };
      float l = sample(0), r = sample(1);
      if (current.spatial)
        l = r = (l + r) * 0.5f;
      out[0] += l * current.gain * current.left;
      out[1] += r * current.gain * current.right;
      out = out.subspan(2);
      fraction = phase % current.denominator;
      used = std::min(used, available);
      head += used;
      available -= used;
      if (!loop)
        remaining -= used;
      continue;
    }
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
void audio_context::render(std::span<float> stereo) noexcept {
  mixer_.apply();
  while (!stereo.empty()) {
    auto frames = static_cast<unsigned>(std::min<std::size_t>(quantum, stereo.size() / 2));
    buses scratch{};
    for (auto& v : pool_)
      v.stream.render(&scratch, frames);
    mixer_.sum(scratch, stereo.first(frames * 2));
    stereo = stereo.subspan(frames * 2);
  }
}
}
