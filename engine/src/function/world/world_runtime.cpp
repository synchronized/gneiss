// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/world/world_runtime.hpp"
#include "function/ecs/scheduler.hpp"
namespace gneiss {
world_runtime::world_runtime(caors::scope& project, caors::executor_ref game,
                             simulation_config config)
    : clock_(config), game_(game), tasks_(project.make_child()), fixed_(config.fixed_delta.count()),
      ecs_(new ecs::scheduler(tasks_.get_stop_token())) {}
world_runtime::~world_runtime() = default;
bool world_runtime::update(const simulation_frame& frame, double delta) noexcept {
  bool ok = ecs_->run(frame.previous_tick, frame.steps, fixed_, delta);
  if (stopping())
    ecs_->close();
  return ok && !stopping();
}
void world_runtime::close_ecs() noexcept { ecs_->close(); }
}
