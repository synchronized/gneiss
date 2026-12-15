// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/application/application.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <source_location>

namespace {
using namespace std::chrono_literals;
using namespace gneiss;

void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok) {
    std::cerr << "宿主检查失败，行号 " << where.line() << std::endl;
    std::abort();
  }
}

void bootstrap() {
  application invalid{0};
  check(invalid.start() == start_result::invalid_config && !invalid.project());
  application failed;
  check(failed.start([](caors::meta::registry_builder&) { return false; }) ==
        start_result::registration_failed);
  check(!failed.project() && failed.phase() == application_phase::stopped);
  static std::stop_source stop;
  application cancelled;
  check(cancelled.start(
            [](caors::meta::registry_builder&) {
              stop.request_stop();
              return true;
            },
            stop.get_token()) == start_result::cancelled);
  check(!cancelled.project() && cancelled.phase() == application_phase::stopped);
}

void world_progress() {
  application host;
  check(host.start() == start_result::ready);
  auto& a = *host.project()->create_world();
  auto& b = *host.project()->create_world();
  a.set_paused(true);
  auto frame = a.next_frame();
  auto fixed = a.next_fixed_step();
  auto other = b.next_fixed_step();
  check(frame && fixed && other && !host.tick(-1ms));
  host.poll();
  check(!frame->ready() && !fixed->ready() && !other->ready());
  check(host.tick(20ms) && frame->ready() && !fixed->ready() && other->ready());
  a.request_stop();
  check(fixed->ready() && !fixed->try_get() && !b.stopping());
  host.request_stop();
  host.poll();
  check(host.phase() == application_phase::stopped);
}

void queue_pressure() {
  application host{2, 1};
  check(host.start() == start_result::ready);
  check(host.start() == start_result::invalid_state);
  auto& project = *host.project();
  auto good = project.load_scene(R"({"revision":17})");
  auto rejected = project.load_scene("{}");
  auto full = project.load_scene("{}");
  check(good && rejected && !full && full.error() == caors::submit_error::full);
  host.poll();
  check(!good->ready() && rejected->ready());
  auto result = rejected->try_get();
  check(result && (*result)->outcome == scene_load::status::rejected);
  host.poll();
  auto loaded = good->try_get();
  check(loaded && (*loaded)->scene && (*loaded)->scene->record.revision == 17);
  auto invalid = project.load_scene("{}");
  check(bool(invalid));
  host.poll();
  host.poll();
  auto error = invalid->try_get();
  check(error && (*error)->outcome == scene_load::status::invalid_data);
  host.request_stop();
  host.poll();
  check(host.phase() == application_phase::stopped);
}

caors::task<void> observe(caors::shared_operation<void> pending) { co_await pending; }

void shutdown_without_frames(bool submitted) {
  application host;
  check(host.start() == start_result::ready);
  auto& project = *host.project();
  std::weak_ptr<const reflection_generation> registry = project.reflection();
  auto& world = *project.create_world();
  world.set_paused(true);
  auto wait = world.spawn(observe(*world.next_fixed_step()));
  auto loading = project.load_scene(R"({"revision":4})");
  check(wait && loading);
  if (submitted)
    host.poll();
  check(!wait->ready() && !loading->ready());
  host.request_stop();
  host.request_stop();
  check(!host.project() && !host.tick(50ms) && !registry.expired());
  check(!project.create_world() && !project.load_scene("{}"));
  for (int i = 0; i < 8 && host.phase() != application_phase::stopped; ++i)
    host.poll();
  check(host.phase() == application_phase::stopped && registry.expired());
  check(wait->cancelled() && loading->ready() && !loading->try_get());
  host.request_stop();
  host.poll();
  check(host.phase() == application_phase::stopped);
}
} // namespace

int main() {
  bootstrap();
  world_progress();
  queue_pressure();
  shutdown_without_frames(false);
  shutdown_without_frames(true);
}
