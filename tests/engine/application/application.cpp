// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <atomic>
#include <caors/platform/detection.h>
#include <caors/serialization/messagepack.h>
#include <chrono>
#include <cstdlib>
#include <gneiss/application/application.h>
#include <gneiss/function/ecs/scheduler.h>
#include <iostream>
#include <source_location>
#include <thread>
#include <vector>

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
  application single{application_options{.background_threads = 1}};
  check(single.start() == start_result::invalid_config &&
        single.phase() == application_phase::stopped);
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

struct reentrant final : vfs::provider {
  application& app;
  project_host& project;
  world_runtime& world;
  explicit reentrant(application& host)
      : app(host), project(*host.project()), world(*project.create_world()) {}
  ~reentrant() override {
    check(!project.create_world() && !project.load_scene("{}") && !world.next_frame());
    check(app.storage().state()->closed);
    app.request_stop();
    app.poll();
    check(app.phase() == application_phase::stopping);
  }
  vfs::open_task open(std::string) const override {
    co_return caors::unexpected{io::error::not_found};
  }
};
void shutdown_reentry() {
  application host;
  check(host.start() == start_result::ready);
  check(bool(host.project()->files().mount("res://", 0, std::make_shared<reentrant>(host))));
  host.request_stop();
  host.poll();
  check(host.phase() == application_phase::stopped);
#if defined(__cpp_exceptions)
  application failed;
  try {
    (void)failed.start([](caors::meta::registry_builder&) -> bool { throw 1; });
    check(false);
  } catch (int) {
    check(!failed.project() && failed.phase() == application_phase::stopped);
  }
#endif
}
void world_progress() {
  application host;
  check(host.start() == start_result::ready);
  check(!host.project()->create_world({.fixed_delta = 0ms}));
  auto& slow = *host.project()->create_world({.fixed_delta = 40ms});
  auto due = slow.next_fixed_step();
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
  check(due && !due->ready());
  a.request_stop();
  check(host.tick(20ms) && due->ready());
  check(fixed->ready() && !fixed->try_get() && !b.stopping());
  host.request_stop();
  host.poll();
  check(host.phase() == application_phase::stopped);
}

void binary_scene() {
  application host;
  check(host.start() == start_result::ready);
  auto& project = *host.project();
  auto generation = project.reflection();
  auto plan = generation->plan<scene_record>();
  check(bool(plan));
  const auto id = caors::guid::literal("898e3044-d439-433c-b029-a89356b1549b");
  auto encoded =
      caors::serialization::messagepack::encode(*plan, scene_record{42, asset::ref<mesh>{id}});
  check(bool(encoded));
  auto input = vfs::memory(host.storage(), {{"scene", io::bytes::copy(encoded->view())}});
  check(input && project.files().mount("res://", 0, *input));
  auto loaded = project.load_scene_file("res://scene", 1024, scene_format::messagepack);
  auto missing = project.load_scene_file("res://absent", 1024);
  auto limited = project.load_scene_file("res://scene", 1, scene_format::messagepack);
  auto wrong = project.load_scene_file("res://scene", 1024);
  check(loaded && missing && limited && wrong);
  while (!loaded->ready() || !missing->ready() || !limited->ready() || !wrong->ready())
    host.poll();
  auto result = loaded->try_get();
  check(result && (*result)->scene && (*result)->scene->geometry == reference_state::unresolved &&
        (*result)->scene->record.geometry.id() == id);
  check((*missing->try_get())->read_error == io::error::not_found);
  check((*limited->try_get())->read_error == io::error::limit);
  check((*wrong->try_get())->outcome == scene_load::status::invalid_data);
  host.request_stop();
  host.poll();
  check(host.phase() == application_phase::stopped);
}
struct frame_probe {
  project_host& project;
  world_runtime& current;
  world_runtime& sibling;
  std::vector<caors::shared_operation<void>>& waits;
  void update() {
    if (!waits.empty())
      return;
    auto* created = project.create_world();
    check(created != nullptr);
    for (auto* world : {&current, &sibling, created}) {
      waits.push_back(*world->next_frame());
      waits.push_back(*world->next_fixed_step());
    }
  }
};

void frame_boundary() {
  std::vector<caors::shared_operation<void>> waits;
  application host;
  check(host.start() == start_result::ready);
  auto& project = *host.project();
  auto& first = *project.create_world();
  auto& second = *project.create_world();
  check(first.entities().add<frame_probe>({}, project, first, second, waits));
  auto before = second.next_frame();
  check(host.tick(20ms) && before->ready() && waits.size() == 6);
  host.poll();
  for (auto& wait : waits)
    check(!wait.ready());
  check(host.tick(0ms));
  for (std::size_t i = 0; i < waits.size(); i += 2)
    check(waits[i].ready() && !waits[i + 1].ready());
  second.request_stop();
  check(waits[3].ready() && !waits[3].try_get());
  check(host.tick(20ms) && waits[1].try_get() && waits[5].try_get());
  host.request_stop();
  host.poll();
  check(host.phase() == application_phase::stopped);
}

caors::task<void> stop_before_update(application& host) {
  host.request_stop();
  co_return;
}

caors::task<void> register_during_poll(world_runtime& world,
                                       std::optional<caors::shared_operation<void>>& wait) {
  wait = *world.next_frame();
  co_return;
}

void game_before_update() {
  application host;
  check(host.start() == start_result::ready);
  auto& world = *host.project()->create_world();
  std::optional<caors::shared_operation<void>> deferred;
  auto task = world.spawn(register_during_poll(world, deferred));
  check(task && host.tick(20ms) && task->ready() && deferred && !deferred->ready());
  check(host.tick(20ms) && deferred->try_get());
  auto frame = world.next_frame();
  auto stop = world.spawn(stop_before_update(host));
  check(frame && stop && !host.tick(20ms));
  while (host.phase() != application_phase::stopped)
    host.poll();
  check(frame->ready() && !frame->try_get() && stop->ready());
}

#if !CAORS_PLATFORM_WEB
struct worker_probe {
  std::thread::id game;
  std::atomic_int& calls;
  void update() const {
    check(std::this_thread::get_id() != game);
    ++calls;
  }
};
#endif

void background() {
  application host{application_options{.background_threads = 2}};
#if CAORS_PLATFORM_WEB
  check(host.start() == start_result::invalid_config);
#else
  check(host.start() == start_result::ready);
  auto& project = *host.project();
  std::atomic_int calls{};
  for (int i = 0; i < 2; ++i) {
    auto* world = project.create_world();
    check(world && world->entities().add<worker_probe>({ecs::phase::update, ecs::affinity::worker},
                                                       std::this_thread::get_id(), calls));
  }
  auto scene = project.load_scene(R"({"revision":17})");
  check(scene && host.tick(20ms) && calls == 2);
  // 只等待后台完成，不再调用 poll。手动执行器不能满足这个条件。
  while (!scene->ready())
    std::this_thread::yield();
  auto result = scene->try_get();
  check(result && (*result)->scene && (*result)->scene->record.revision == 17);
  auto pending = project.load_scene("{}");
  check(bool(pending));
  host.poll();
  host.request_stop();
  while (host.phase() != application_phase::stopped) {
    host.poll();
    std::this_thread::yield();
  }
  check(pending->ready() && calls == 2);
#endif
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
  shutdown_reentry();
  world_progress();
  frame_boundary();
  game_before_update();
  background();
  binary_scene();
  queue_pressure();
  shutdown_without_frames(false);
  shutdown_without_frames(true);
}
