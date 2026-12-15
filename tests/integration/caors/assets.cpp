// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/application.hpp"
#include <caors/platform/detection.h>
#include <caors/serialization/messagepack.h>
#include <cstdlib>
#include <iostream>
#include <source_location>
#if !CAORS_PLATFORM_WEB
#include <thread>
#endif
namespace {
using namespace gneiss;
using asset::error;
using asset::phase;
constexpr auto scene_id = caors::guid::literal("28c9b77f-d4f1-4a07-a84e-1c8ac51d74aa");
constexpr asset::ref<scene_record> scene{scene_id};
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok) {
    std::cerr << "资产检查失败 " << at.line() << std::endl;
    std::abort();
  }
}
struct files final : vfs::provider {
  std::shared_ptr<io::limits> storage;
  mutable int opened{};
  io::bytes binary;
  std::optional<caors::shared_operation<void>> gate;
  vfs::open_task open(std::string path) const override {
    ++opened;
#if defined(__cpp_exceptions)
    if (path == "throws")
      throw 1;
#endif
    if (path == "missing")
      co_return caors::unexpected{io::error::not_found};
    if (path == "delayed") {
      auto wait = co_await gate->observe();
      if (!wait)
        co_return caors::unexpected{io::error::cancelled};
    }
    if (path == "binary")
      co_return io::file_handle::memory(storage, binary);
    std::string_view json = path == "bad"      ? "{}"
                            : path == "second" ? R"({"revision":2})"
                                               : R"({"revision":1})";
    co_return io::file_handle::memory(storage, io::bytes::copy(std::as_bytes(std::span{json})));
  }
};
struct fixture {
  application app;
  std::shared_ptr<files> input = std::make_shared<files>();
  fixture() {
    check(app.start() == start_result::ready);
    input->storage = app.storage().state();
    check(bool(app.project()->files().mount("res://", 0, input)));
  }
  asset::manager& manager() { return app.project()->assets(); }
  caors::stable_type_id type() {
    return app.project()->reflection()->registry.resolve<scene_record>().stable_id();
  }
  void set(std::uint64_t revision, std::string path) {
    check(bool(manager().set_source(scene_id, {type(), revision, "res://" + path, 1024})));
  }
  void drain() {
    for (int i = 0; i < 12; ++i)
      app.poll();
  }
  ~fixture() {
    app.request_stop();
    while (app.phase() != application_phase::stopped)
      app.poll();
  }
};
void catalog_checks() {
  fixture f;
  auto generation = f.app.project()->reflection();
  auto other = build_generation();
  auto& registry = generation->registry;
  auto& plans = generation->plans;
  caors::stable_type_id ids[]{f.type(), f.type()};
  check(!asset::catalog::build(registry, plans, ids));
  ids[1] = {};
  check(!asset::catalog::build(registry, plans, ids));
  check(!asset::catalog::build(registry, other->plans, std::span{ids}.first(1)));
  // 一个可序列化的注册根若未声明 Loader，不能进入运行时目录。
  caors::meta::registry_builder builder;
  namespace ser = caors::serialization;
  check(!builder.type<scene_record>(ids[0])
             .property<&scene_record::revision>("revision")(ser::field{})
             .metadata(ser::record{})
             .commit()
             .failed());
  auto no_loader = builder.build();
  check(bool(no_loader));
  ser::plan_set_builder draft{*no_loader};
  check(
      !draft
           .add_root<scene_record>(ser::plan_operation::capture | ser::plan_operation::restore_into)
           .failed());
  auto no_loader_plans = draft.build();
  check(no_loader_plans &&
        !asset::catalog::build(*no_loader, *no_loader_plans, std::span{ids}.first(1)));
  check(!generation->loaders.find(caors::type_id_of<mesh>()));
  auto& m = f.manager();
  check(m.acquire(scene).error() == error::missing);
  check(m.acquire(asset::ref<mesh>{}).error() == error::invalid);
  check(m.set_source(scene_id, {{}, 1, "res://first", 16}).error() == error::unsupported);
  f.set(1, "first");
  check(m.acquire(asset::ref<mesh>{scene_id}).error() == error::type_mismatch);
  check(!m.find_resident(scene) && f.input->opened == 0);
}
void binary_reload() {
  fixture f;
  auto& m = f.manager();
  f.set(1, "first");
  auto h = *m.acquire(scene);
  f.drain();
  auto generation = f.app.project()->reflection();
  auto encoded = caors::serialization::messagepack::encode(*generation->plan<scene_record>(),
                                                           scene_record{17, {}});
  check(bool(encoded));
  f.input->binary = io::bytes::copy(encoded->view());
  auto before = h.try_snapshot();
  check(before && (*before)->revision == 1);
  check(bool(
      m.set_source(scene_id, {f.type(), 2, "res://binary", 1024, asset::encoding::messagepack})));
  check(h.ready() && h.status().state == phase::loading);
  f.drain();
  auto after = h.try_snapshot();
  check(after && after->revision() == 2 && (*after)->revision == 17 && (*before)->revision == 1);
}
void residency() {
  std::optional<asset::snapshot<scene_record>> retained;
  asset::handle<scene_record> survivor;
  std::weak_ptr<const reflection_generation> generation;
  {
    fixture f;
    generation = f.app.project()->reflection();
    auto& m = f.manager();
    f.set(1, "first");
    auto a = m.acquire(scene);
    auto b = m.acquire(scene);
    check(a && b && a->status().demand == 2 && !a->ready());
    auto copy = *a;
    a->reset();
    check(copy.status().demand == 2);
    f.drain();
    check(copy.ready() && f.input->opened == 1 && !m.evict(scene_id));
    retained = copy.try_snapshot();
    check(retained && retained->revision() == 1 && (*retained)->revision == 1);
    b->reset();
    check(copy.status().demand == 1);
#if !CAORS_PLATFORM_WEB
    std::jthread release([h = std::move(copy)]() mutable {
      check(h.ready());
      h.reset();
    });
    release.join();
#else
    copy.reset();
#endif
    check(m.evict(scene_id) && !m.find_resident(scene) &&
          m.resident_bytes() == sizeof(scene_record));
    f.set(2, "second");
    survivor = *m.acquire(scene);
    f.drain();
    check(survivor.try_snapshot()->revision() == 2 &&
          m.resident_bytes() == 2 * sizeof(scene_record));
    retained.reset();
    check(m.resident_bytes() == sizeof(scene_record));
    retained = m.find_resident(scene);
    f.set(3, "bad");
    f.drain();
    auto report = survivor.status();
    check(report.state == phase::failed && report.last_error->reason == error::decode &&
          report.last_error->revision == 3);
    check(survivor.ready() && survivor.try_snapshot()->revision() == 2);
#if defined(__cpp_exceptions)
    f.set(4, "throws");
    f.drain();
    check(survivor.status().last_error->cause == io::error::failed && survivor.ready());
#endif
    f.set(5, "missing");
    f.drain();
    check(survivor.status().last_error->cause == io::error::not_found && survivor.ready());
    check(m.set_source(scene_id, {f.type(), 3, "res://first", 1024}).error() == error::stale);
  }
  check(survivor.status().state == phase::closed && !survivor.ready());
  check(!generation.expired() && (*retained)->revision == 2);
  retained.reset();
  check(generation.expired());
}
void out_of_order(bool remove) {
  fixture f;
  auto& m = f.manager();
  auto& a = *f.app.project()->create_world();
  auto& b = *f.app.project()->create_world();
  f.input->gate = *b.next_frame();
  f.set(1, "delayed");
  auto old = *m.acquire(scene);
  auto first = a.spawn(m.load_async(scene));
  auto second = b.spawn(m.load_async(scene));
  auto third = b.spawn(m.load_async(scene));
  check(first && second && third);
  f.drain();
  check(!second->ready() && f.input->opened == 1);
  a.request_stop();
  f.drain();
  check(first->ready() && !third->ready());
  if (remove) {
    check(bool(m.remove(scene_id)));
    check(old.status().state == phase::removed && !old.ready() &&
          m.acquire(scene).error() == error::removed);
  }
  f.set(2, "second");
  auto current = *m.acquire(scene);
  f.drain();
  check(current.ready() && current.try_snapshot()->revision() == 2 && f.input->opened == 2);
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(second->ready() && third->ready());
  auto s = std::move(*second).get();
  auto t = std::move(*third).get();
  check(s && t && s->revision() == 1 && s->get() == t->get() && (*s)->revision == 1);
  check(current.try_snapshot()->revision() == 2 && old.ready() != remove);
  if (!remove)
    check(old.try_snapshot()->revision() == 2);
  check(m.remove(scene_id) && !current.ready() && !m.find_resident(scene) && (*s)->revision == 1);
}
void pressure() {
  fixture f;
  caors::manual_executor game{1}, data{1};
  caors::async_runtime host;
  asset::manager m{f.app.project()->reflection(), f.app.project()->files(),  host.root_scope(),
                   caors::executor_ref{game},     caors::executor_ref{data}, sizeof(scene_record)};
  auto drain = [&] {
    while (!host.drained()) {
      game.poll();
      data.poll();
    }
  };
  auto another = caors::guid::literal("894e6a4b-c7ec-402f-b294-dcf13beddd22");
  check(bool(m.set_source(scene_id, {f.type(), 1, "res://first", 512})));
  check(bool(m.set_source(another, {f.type(), 1, "res://second", 512})));
  auto first = *m.acquire(scene);
  asset::ref<scene_record> second{another};
  auto rejected = *m.acquire(second);
  check(rejected.status().last_error->reason == error::busy);
  drain();
  check(first.ready() && !rejected.ready());
  auto pin = first.try_snapshot();
  first.reset();
  check(m.evict(scene_id));
  auto retry = *m.acquire(second);
  drain();
  check(!retry.ready() && retry.status().last_error->reason == error::budget);
  pin.reset();
  check(m.resident_bytes() == 0);
  auto ready = *m.acquire(second);
  drain();
  check(ready.ready() && rejected.ready() && retry.ready() && !ready.status().last_error);
  m.close();
  check(m.acquire(second).error() == error::closed && !ready.ready());
  game.close();
  data.close();
}
void shutdown() {
  fixture f;
  auto& b = *f.app.project()->create_world();
  f.input->gate = *b.next_frame();
  f.set(1, "delayed");
  auto h = *f.manager().acquire(scene);
  f.drain();
  check(f.input->opened == 1 && h.status().state == phase::loading);
  f.app.request_stop();
  f.drain();
  check(f.app.phase() == application_phase::stopped && h.status().state == phase::closed &&
        !h.ready());
}
}
int main() {
  catalog_checks();
  binary_reload();
  residency();
  out_of_order(false);
  out_of_order(true);
  pressure();
  shutdown();
}
