// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/function/ecs/scheduler.h>
#include <gneiss/function/world/world_runtime.h>
namespace gneiss {
world_runtime::world_runtime(caors::scope& project, caors::executor_ref game,
                             simulation_config config)
    : clock_(config), game_(game), tasks_(project.make_child()), fixed_(config.fixed_delta.count()),
      ecs_(new ecs::scheduler(tasks_.get_stop_token())) {}
world_runtime::~world_runtime() = default;
bool world_runtime::stopped() const noexcept {
  return stopping() && tasks_.empty() && !requesting_stop_ && !advancing_ && !ecs_->busy();
}
bool world_runtime::update(const simulation_frame& frame, double delta) noexcept {
  bool ok = ecs_->run(frame.previous_tick, frame.steps, fixed_, delta);
  if (stopping())
    ecs_->close();
  return ok && !stopping();
}
void world_runtime::close_ecs() noexcept { ecs_->close(); }
}
