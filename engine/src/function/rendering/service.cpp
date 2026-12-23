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
  scenes_.emplace(&world, world_scene{std::move(scene), {}});
  return true;
}
bool service::detach(world_runtime& world) { return scenes_.erase(&world) != 0; }
namespace render = granit::rendering;
std::optional<render::sync_point> service::applied(world_runtime& world) const {
  auto it = scenes_.find(&world);
  if (it == scenes_.end() || world.stopping())
    return {};
  return it->second.scene.applied();
}
render::scene_result<caors::vector<render::object_id>>
service::apply(world_runtime& world, render::sync_point next,
               std::span<const render::change> changes) {
  auto it = scenes_.find(&world);
  if (it == scenes_.end() || world.stopping())
    return caors::unexpected{render::scene_issue::invalid_epoch};
  return it->second.scene.apply(next, changes);
}

render::material_result<void> service::begin_forward(world_runtime& world, const observation& input,
                                                     const render::forward_renderer& renderer) {
  auto it = scenes_.find(&world);
  if (it == scenes_.end() || world.stopping())
    return caors::unexpected{render::material_issue::stale};
  if (!input.id)
    return caors::unexpected{render::material_issue::invalid_parameter};
  auto& entry = it->second;
  auto snapshot = entry.scene.publish();
  if (!snapshot)
    return caors::unexpected{snapshot.error() == render::scene_issue::capacity
                                 ? render::material_issue::not_ready
                                 : render::material_issue::allocation_failed};
  render::view view;
  if (!view.consume(std::move(*snapshot), input.camera, input.extent))
    return caors::unexpected{render::material_issue::invalid_parameter};
  auto [slot, created] = entry.views.try_emplace(input.id);
  auto result =
      renderer.begin(device_, slot->second, {view, input.sun, input.shadows, input.exposure});
  if (!result && created)
    entry.views.erase(slot);
  return result;
}
std::optional<render::material_result<render::forward_recipe>>
service::take_forward(world_runtime& world, std::uint64_t id) {
  auto it = scenes_.find(&world);
  if (it != scenes_.end() && !world.stopping()) {
    auto& views = it->second.views;
    if (auto slot = views.find(id); slot != views.end())
      return slot->second.try_take(device_);
  }
  return caors::unexpected{render::material_issue::stale};
}
bool service::release_view(world_runtime& world, std::uint64_t id) {
  auto it = scenes_.find(&world);
  return it != scenes_.end() && it->second.views.erase(id) != 0;
}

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
  auto snapshot = it->second.scene.publish();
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
