// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/function/ecs/scheduler.h>
#include <gneiss/function/world/world.h>
namespace gneiss {
world::world(caors::scope& project, caors::executor_ref game, simulation_config config)
    : clock_(config), game_(game), tasks_(project.make_child()), fixed_(config.fixed_delta.count()),
      ecs_(new ecs::scheduler(tasks_.get_stop_token())) {}
world::~world() = default;
ecs::entity_store& world::entities() noexcept { return *ecs_; }
bool world::stopped() const noexcept {
  return stopping() && tasks_.empty() && !requesting_stop_ && !advancing_ && !ecs_->busy();
}
bool world::update(const simulation_frame& frame, double delta) noexcept {
  bool ok = ecs_->run(frame.previous_tick, frame.steps, fixed_, delta);
  if (stopping())
    ecs_->close();
  return ok && !stopping();
}
void world::close_ecs() noexcept { ecs_->close(); }
}
