// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/application.hpp"
#include <atomic>
#include <bit>
#include <cmath>
#include <miniaudio.h>
namespace gneiss {
namespace {
constexpr std::uint32_t capacity = 1024;
// 保留源与输出采样率的整数比，避免 44100/48000 逐帧累积舍入误差。
constexpr std::uint64_t unit = 65536;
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
  desired = {};
  pitch = 1;
  emitter.reset();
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
  if (closed_ || !source || !valid_gain(gain))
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
    v.desired.gain = gain;
    v.desired.step = (*v.source)->rate * unit;
    v.desired.denominator = rate_ * unit;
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
bool audio_context::channel::has_space() const noexcept {
  return put.load(std::memory_order_relaxed) - take.load(std::memory_order_acquire) < limit;
}
bool audio_context::voice::change(channel::command next) noexcept {
  if (status.ended || status.failure || (!restart && !stream.submit(next)))
    return false;
  desired = next;
  status.paused = next.paused;
  return true;
}
bool audio_context::route(voice_id id, audio_bus bus) noexcept {
  auto* v = find(id);
  if (!v || static_cast<unsigned>(bus) >= bus_count)
    return false;
  auto next = v->desired;
  next.bus = static_cast<unsigned>(bus);
  return v->change(next);
}
bool audio_context::bus_mixer::submit(bus_update update) noexcept {
  auto pos = put.load(std::memory_order_relaxed);
  if (pos - take.load(std::memory_order_acquire) >= queue.size())
    return false;
  queue[pos % queue.size()] = update;
  put.store(pos + 1, std::memory_order_release);
  return true;
}
bool audio_context::connect(audio_bus child, audio_bus parent) noexcept {
  auto c = static_cast<unsigned>(child), p = static_cast<unsigned>(parent);
  if (closed_ || !c || c >= bus_count || p >= bus_count)
    return false;
  for (auto i = p; i; i = mixer_.parents[i])
    if (i == c)
      return false;
  if (!mixer_.submit({bus_update::action::link, c, p}))
    return false;
  mixer_.parents[c] = p;
  return true;
}
bool audio_context::bus_volume(audio_bus bus, float target, std::uint32_t frames) noexcept {
  auto b = static_cast<unsigned>(bus);
  return !closed_ && b < bus_count && valid_gain(target) &&
         mixer_.submit({bus_update::action::gain, b, frames, target});
}
bool audio_context::mute(audio_bus bus, bool muted) noexcept {
  auto b = static_cast<unsigned>(bus);
  return !closed_ && b < bus_count && mixer_.submit({bus_update::action::mute, b, muted ? 1u : 0u});
}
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
namespace {
bool normalize_pose(audio_pose& pose) {
  for (auto& vector : {pose.position, pose.velocity, pose.forward, pose.up})
    for (auto x : vector)
      if (!std::isfinite(x) || std::abs(x) > 1e10f)
        return false;
  auto normalize = [](auto& v) {
    auto length = std::hypot(v[0], v[1], v[2]);
    if (length < 1e-6f)
      return false;
    for (auto& x : v)
      x /= length;
    return true;
  };
  if (!normalize(pose.forward) || !normalize(pose.up))
    return false;
  float projection{};
  for (unsigned i = 0; i < 3; ++i)
    projection += pose.forward[i] * pose.up[i];
  for (unsigned i = 0; i < 3; ++i)
    pose.up[i] -= pose.forward[i] * projection;
  return normalize(pose.up);
}
}
bool audio_context::project_sound(const voice& v, channel::command& next,
                                  const emitter_pose* emitter, const audio_pose* listener,
                                  float pitch) const noexcept {
  next = v.desired;
  next.step = (*v.source)->rate * static_cast<std::uint64_t>(std::llround(pitch * 65536.0));
  next.spatial = emitter != nullptr;
  next.left = next.right = 1;
  if (!emitter)
    return true;
  if (!listener)
    return false;
  // 在控制端对单位单声道信号求声道增益，回调只消费值副本。
  ma_spatializer_listener ear{};
  ma_spatializer source{};
  auto lc = ma_spatializer_listener_config_init(2);
  auto sc = ma_spatializer_config_init(1, 2);
  sc.gainSmoothTimeInFrames = 0;
  sc.coneInnerAngleInRadians = emitter->inner;
  sc.coneOuterAngleInRadians = emitter->outer;
  sc.coneOuterGain = emitter->outer_gain;
  alignas(64) std::array<std::byte, 1024> lh{}, sh{};
  std::size_t bytes{};
  if (ma_spatializer_listener_get_heap_size(&lc, &bytes) != MA_SUCCESS || bytes > lh.size() ||
      ma_spatializer_get_heap_size(&sc, &bytes) != MA_SUCCESS || bytes > sh.size() ||
      ma_spatializer_listener_init_preallocated(&lc, lh.data(), &ear) != MA_SUCCESS)
    return false;
  if (ma_spatializer_init_preallocated(&sc, sh.data(), &source) != MA_SUCCESS) {
    ma_spatializer_listener_uninit(&ear, nullptr);
    return false;
  }
  auto set = [](auto fn, auto* target, const auto& v) { fn(target, v[0], v[1], v[2]); };
  set(ma_spatializer_listener_set_position, &ear, listener->position);
  set(ma_spatializer_listener_set_velocity, &ear, listener->velocity);
  set(ma_spatializer_listener_set_direction, &ear, listener->forward);
  set(ma_spatializer_listener_set_world_up, &ear, listener->up);
  set(ma_spatializer_set_position, &source, emitter->transform.position);
  set(ma_spatializer_set_velocity, &source, emitter->transform.velocity);
  set(ma_spatializer_set_direction, &source, emitter->transform.forward);
  float input = 1;
  float output[2]{};
  auto result = ma_spatializer_process_pcm_frames(&source, &ear, output, &input, 1);
  auto doppler = source.dopplerPitch;
  ma_spatializer_uninit(&source, nullptr);
  ma_spatializer_listener_uninit(&ear, nullptr);
  if (result != MA_SUCCESS || !std::isfinite(doppler) || !std::isfinite(output[0]) ||
      !std::isfinite(output[1]))
    return false;
  next.step =
      (*v.source)->rate *
      static_cast<std::uint64_t>(std::llround(pitch * 65536.0 * std::clamp(doppler, 0.5f, 2.f)));
  next.left = output[0];
  next.right = output[1];
  return true;
}
bool audio_context::pitch(voice_id id, float factor) noexcept {
  auto* v = find(id);
  if (!v || !v->source || !(factor >= 0.25f && factor <= 4.f))
    return false;
  channel::command next;
  auto found = listeners_.find(v->world);
  if (!project_sound(*v, next, v->emitter ? &*v->emitter : nullptr,
                     found == listeners_.end() ? nullptr : &found->second, factor) ||
      !v->change(next))
    return false;
  v->pitch = factor;
  return true;
}
bool audio_context::emitter(voice_id id, std::optional<emitter_pose> pose) noexcept {
  auto* v = find(id);
  if (!v || !v->source || !v->world || v->world->stopping())
    return false;
  if (pose && (!normalize_pose(pose->transform) || !valid_gain(pose->outer_gain) ||
               !(pose->inner >= 0 && pose->inner <= pose->outer && pose->outer <= 6.283186f)))
    return false;
  auto found = listeners_.find(v->world);
  channel::command next;
  if (!project_sound(*v, next, pose ? &*pose : nullptr,
                     found == listeners_.end() ? nullptr : &found->second, v->pitch) ||
      !v->change(next))
    return false;
  v->emitter = pose;
  return true;
}
bool audio_context::listener(world_runtime& world, const audio_pose& pose) {
  auto normalized = pose;
  if (closed_ || world.stopping() || !normalize_pose(normalized) ||
      std::none_of(project_.worlds_.begin(), project_.worlds_.end(),
                   [&](auto& w) { return &w == &world; }))
    return false;
  // 唯一生产端先检查每路队列，再提交同一次监听更新。
  std::array<std::optional<channel::command>, 16> updates{};
  for (std::size_t i = 0; i < pool_.size(); ++i) {
    auto& v = pool_[i];
    if (v.world != &world || !v.emitter || v.retiring || v.status.failure || v.status.ended)
      continue;
    if ((!v.restart && !v.stream.has_space()) ||
        !project_sound(v, updates[i].emplace(), &*v.emitter, &normalized, v.pitch))
      return false;
  }
  listeners_[&world] = normalized;
  for (std::size_t i = 0; i < pool_.size(); ++i)
    if (updates[i])
      pool_[i].change(*updates[i]);
  return true;
}
bool audio_context::pause(voice_id id, bool paused) noexcept {
  auto* v = find(id);
  if (!v || v->status.ended || v->status.failure)
    return false;
  auto next = v->desired;
  next.paused = paused;
  return v->change(next);
}
bool audio_context::volume(voice_id id, float gain) noexcept {
  auto* v = find(id);
  if (!v || !valid_gain(gain) || v->status.ended || v->status.failure)
    return false;
  auto next = v->desired;
  next.gain = gain;
  return v->change(next);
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
  listeners_.clear();
  for (auto& v : pool_)
    retire(v);
}
void audio_context::poll() {
  std::erase_if(listeners_, [](auto& pair) { return pair.first->stopping(); });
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
void audio_context::voice::arm() noexcept {
  observed = 0;
  restart = false;
  stream.start((*source)->frames - status.cursor, loop, desired);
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
