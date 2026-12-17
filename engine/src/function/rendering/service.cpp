// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "service.h"
#include <algorithm>
#include <caors/profiling/profiling.h>

namespace gneiss::rendering {
namespace gpu = granit::gpu;
service::~service() {
  if (active_)
    stop(*active_);
}
bool service::attach(world_runtime& world) {
  if (world.stopping() || scenes_.contains(&world) || epoch_ == UINT64_MAX)
    return false;
  granit::rendering::scene scene{2};
  if (scene.replace({++epoch_, 0}, {}).failed())
    return false;
  scenes_.emplace(&world, std::move(scene));
  return true;
}
bool service::detach(world_runtime& world) { return scenes_.erase(&world) != 0; }
std::optional<gpu::capture_id> service::start() {
  if (active_ || !device_.profiling_capabilities().render)
    return {};
  auto result = device_.start_profiling({true, false, false});
  if (result.failed())
    return {};
  return active_ = result.value();
}
bool service::stop(gpu::capture_id capture) {
  if (active_ != capture || !device_.stop_profiling(capture))
    return false;
  active_.reset();
  return true;
}

std::optional<gpu::submission> service::clear(world_runtime& world, gpu::texture_view_ref target,
                                              std::uint64_t frame) {
  auto it = scenes_.find(&world);
  if (it == scenes_.end() || world.stopping())
    return {};
  auto snapshot = it->second.publish();
  if (snapshot.failed())
    return {};
  CAORS_PROFILE_SCOPE("render.prepare");
  auto encoder = device_.create_command_encoder();
  if (encoder.failed() ||
      encoder.value()
          .begin_render_pass(target, gpu::attachment_load::clear, {}, {}, "Gneiss.Clear")
          .failed() ||
      encoder.value().end_pass().failed())
    return {};
  auto commands = std::move(encoder.value()).finish();
  if (commands.failed())
    return {};
  auto result = device_.default_queue().submit(commands.value());
  if (active_ && result.observer) {
    auto& slot = pending_[cursor_++ % pending_.size()];
    if (slot)
      ++unmatched_;
    slot = association{*active_, result.observer->point(), snapshot.value().applied().epoch, frame};
  }
  return std::move(result.observer);
}

std::size_t service::collect(std::span<timing> output) {
  std::array<gpu::profile_sample, 8> samples;
  auto batch =
      device_.collect_profiles(std::span{samples}.first(std::min(samples.size(), output.size())));
  std::size_t count = 0;
  for (auto& s : std::span{samples}.first(batch.count)) {
    auto it = std::find_if(pending_.begin(), pending_.end(), [&](const auto& slot) {
      return slot && slot->capture == s.capture && slot->point == s.submission;
    });
    if (it == pending_.end() || s.kind != gpu::profile_kind::render ||
        std::string_view(s.name.data()) != "Gneiss.Clear") {
      ++unmatched_;
      continue;
    }
    auto source = **it;
    it->reset();
    if (!s.duration)
      continue;
    output[count++] = {s.capture, source.epoch, source.frame, *s.duration};
    CAORS_PROFILE_PLOT("gpu.clear_duration_ns", s.duration->count());
  }
  return count;
}
}
