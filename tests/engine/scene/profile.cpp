// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <array>
#include <caors/serialization/json.h>
#include <chrono>
#include <cstdlib>
#include <gneiss/application/application.h>
#include <gneiss/function/ecs/scheduler.h>
#include <gneiss/function/scene/scene_instance.h>
#include <gneiss/resource/scene/document.h>
#include <iostream>
#include <source_location>
#include <string_view>
#include <thread>

namespace {
using namespace gneiss;
using namespace gneiss::scene;
using namespace std::chrono_literals;
void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok) {
    std::cerr << "采集场景检查失败 " << where.line() << std::endl;
    std::abort();
  }
}

struct counter {
  int& updates;
  void update() { ++updates; }
};

void measure(application& app) {
  using clock = std::chrono::steady_clock;
  std::array<double, 4096> times;
  for (auto& sample : times) {
    auto start = clock::now();
    check(app.tick(17ms));
    sample = std::chrono::duration<double, std::micro>(clock::now() - start).count();
  }
  std::sort(times.begin(), times.end());
  std::cout << "tick_us n=" << times.size();
  for (auto percentile : {50, 95, 99, 100})
    std::cout << " p" << percentile << "=" << times[(times.size() * percentile - 1) / 100];
  std::cout << std::endl;
}
}

int main(int argc, char** argv) {
  auto mode = argc == 2 ? std::string_view{argv[1]} : std::string_view{};
  const bool trace = mode == "--trace";
  if (argc > 1 && !trace && mode != "--capture" && mode != "--bench" && mode != "--poll")
    return 2;
  if (!mode.empty() && !trace)
    std::this_thread::sleep_for(4s);
  constexpr auto id = guid::literal("02142f60-4307-42b1-a555-8ba917dda5e7");
  constexpr auto root = guid::literal("c93bb069-37ec-4cb2-86f1-82d9fbabbd3c");
  int updates = 0;
  application app;
  check(app.start() == start_result::ready);
  auto& host = *app.project();
  auto* a = host.create_world();
  auto* b = host.create_world();
  check(a && b);
  if (mode == "--poll") {
    for (int i = 0; i < 17; ++i)
      app.poll();
    app.request_stop();
    while (app.phase() != application_phase::stopped)
      app.poll();
    std::this_thread::sleep_for(1s);
    return 0;
  }
  check(a->systems().add<counter>({}, updates));
  scene_asset source{{object_record{{{}, root}, {}, 0, "节点", true, {}}}};
  auto text = caors::serialization::json::encode(*encode(source));
  check(bool(text));
  auto json = std::as_bytes(std::span{text->data(), text->size()});
  auto files = vfs::memory(app.storage(), {{"level", io::bytes::copy(json)}});
  check(files && host.files().mount("res://", 0, *files));
  check(bool(host.assets().set_source(id, {scene_asset::type, 1, "res://level", json.size()})));
  std::shared_ptr<caors::trace_buffer> buffer;
  caors::capture_id session{};
  if (trace) {
    buffer = std::make_shared<caors::trace_buffer>(64);
    session = buffer->start();
    check(bool(session));
    host.assets().set_load_trace(buffer, session);
  }
  auto first = prepared::instantiate_async(host, *a, asset::ref<scene_asset>{id});
  auto second = prepared::instantiate_async(host, *b, asset::ref<scene_asset>{id});
  check(first && second);
  for (int i = 0; i < 16; ++i)
    app.poll();
  check(first->ready() && second->ready());
  if (trace) {
    host.assets().set_load_trace();
    check(buffer->stop(session) && !buffer->dropped());
    std::array<caors::captured_event, 64> events;
    auto count = buffer->snapshot(session, events);
    check(count && count <= events.size());
    std::cout << "event,trace,attempt,span,parent,begin_ns,end_ns\n";
    for (auto& e : std::span{events}.first(count)) {
      check(!e.incomplete && e.context.trace == events.front().context.trace);
      auto ns = [&](auto point) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(point - events.front().begin)
            .count();
      };
      std::cout << e.name() << ',' << e.context.trace << ',' << e.context.correlation << ','
                << e.context.span << ',' << e.context.parent << ',' << ns(e.begin) << ','
                << ns(e.end) << '\n';
    }
  }
  auto x = std::move(*first).get(), y = std::move(*second).get();
  check(x && y && !x->id() && !y->id());
  check(app.tick(0ms) && x->id() && y->id() && x->id() != y->id());
  check(x->find(a->entities(), object_address{{}, root}) &&
        y->find(b->entities(), object_address{{}, root}));
  app.poll();
  check(app.tick(40ms) && updates == 2);
  if (mode == "--bench")
    measure(app);
  a->request_stop();
  app.poll();
  check(bool(y->find(b->entities(), object_address{{}, root})));
  app.request_stop();
  while (app.phase() != application_phase::stopped)
    app.poll();
  if (!mode.empty() && !trace)
    std::this_thread::sleep_for(1s);
}
