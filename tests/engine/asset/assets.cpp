// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <caors/platform/detection.h>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <cstdlib>
#include <cstring>
#include <gneiss/application/application.h>
#include <gneiss/function/asset/asset_binding.h>
#include <gneiss/function/ecs/component.h>
#include <iostream>
#include <iterator>
#include <map>
#include <source_location>
#include <vector>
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
  io::bytes loose, other;
  mutable int opened{};
  struct timing {
    int now{}, accepted{-1}, finished{-1};
  };
  mutable std::optional<timing> clock;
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
    if (path == "delayed" || (path == "loose" && gate)) {
      if (clock)
        clock->accepted = clock->now;
      auto wait = co_await gate->observe();
      if (clock)
        clock->finished = clock->now;
      if (!wait)
        co_return caors::unexpected{io::error::cancelled};
    }
    if (path == "loose" || path == "other")
      co_return io::file_handle::memory(storage, path == "loose" ? loose : other);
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
  explicit fixture(register_project extra = nullptr, application_options options = {})
      : app(options) {
    check(app.start(extra) == start_result::ready);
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

// 由 Python struct.pack 与 hashlib 独立编码的固定样本，含两字节元数据与六字节填充。
using buffer = std::vector<std::byte>;
buffer unhex(std::string_view s) {
  buffer out;
  auto nibble = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
  for (std::size_t j = 0; j < s.size(); j += 2)
    out.push_back(std::byte((nibble(s[j]) << 4) | nibble(s[j + 1])));
  return out;
}
void world_binding() {
  using slot = asset_slot<scene_record>;
  const slot initial{scene};
  check(initial.source == scene && !initial.profile && !initial.value && !initial.failure);
  using reference = asset::ref<scene_record>;
  fixture f([](caors::meta::registry_builder& builder) {
    return !builder
                .type<reference>(
                    caors::stable_type_id::literal("a5c71bd6-17e7-4787-994b-1c176aa3546a"))
                .commit()
                .failed() &&
           !builder
                .type<slot>(caors::stable_type_id::literal("cd441f04-a356-4f6c-95f3-a790d21a407d"))
                .capability<ecs::component>({ecs::component_adapter::describe<slot>()})
                .commit()
                .failed();
  });
  auto& a = *f.app.project()->create_world();
  auto& b = *f.app.project()->create_world();
  auto id = a.entities().create(), target = b.entities().create();
  auto generation = f.app.project()->reflection();
  auto* desc = generation->components.find(caors::type_id_of<slot>());
  check(desc && desc->description.same_context_type(generation->registry.resolve<reference>()));
  check(a.entities().emplace<slot>(id) && b.entities().emplace<slot>(target));
  f.input->gate = *b.next_frame();
  f.set(1, "delayed");
  auto first = load_slot(a, f.manager(), id, scene);
  auto old = load_slot(b, f.manager(), target, scene);
  auto current = load_slot(b, f.manager(), target, scene);
  check(first && old && current);
  f.drain();
  check(f.input->opened == 1 && !current->ready());
  a.request_stop();
  f.drain();
  check(first->ready() && !current->ready());
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(old->ready() && current->ready() && f.input->opened == 1);
  auto stale = std::move(*old).get();
  auto fresh = std::move(*current).get();
  check(stale.admitted == ecs::admission::accepted &&
        fresh.completion.status() == ecs::outcome::pending);
  check(f.app.tick(simulation_clock::seconds{0}));
  check(stale.completion.status() == ecs::outcome::rejected &&
        fresh.completion.status() == ecs::outcome::committed);
  check(b.entities().inspect<slot>(target, [](auto& entry) {
    check(entry.value && (*entry.value)->revision == 1 && !entry.failure);
  }));
  check(ecs::component_adapter::capture(
      *desc, b.entities(), target,
      [](caors::meta::const_any_ref source) { check(*source.try_cast<reference>() == scene); }));
  auto change = [&](const reference& ref) {
    ecs::transaction tx;
    check(ecs::component_adapter::update(*desc, tx, *b.entities().version<slot>(target),
                                         caors::meta::make_any_ref(desc->description, ref)));
    ecs::command_buffer batch;
    auto result = batch.submit(std::move(tx));
    check(b.entities().commit(batch) && result.status() == ecs::outcome::committed);
  };
  change(scene);
  check(b.entities().inspect<slot>(target, [](auto& entry) { check(entry.value.has_value()); }));
  change({});
  check(b.entities().inspect<slot>(
      target, [](auto& entry) { check(entry.source.empty() && !entry.value && !entry.failure); }));
  check(f.input->opened == 1);
  auto replaced = load_slot(b, f.manager(), target, scene);
  f.drain();
  check(replaced && replaced->ready());
  auto late = std::move(*replaced).get();
  check(b.entities().remove<slot>(target) && b.entities().emplace<slot>(target));
  check(f.app.tick(simulation_clock::seconds{0}) &&
        late.completion.status() == ecs::outcome::rejected);
  check(b.entities().inspect<slot>(target,
                                   [](auto& entry) { check(!entry.value && !entry.failure); }));
}
void shared_chunk(const buffer& blob, const buffer& manifest) {
  fixture f;
  auto& a = *f.app.project()->create_world();
  auto& b = *f.app.project()->create_world();
  auto& m = f.manager();
  f.input->loose = io::bytes::copy(blob);
  f.input->gate = *b.next_frame();
  check(bool(m.install_index(io::bytes::copy(manifest), *caors::sha256(manifest))));
  auto first = a.spawn(m.read_chunk_async({scene_id, 0}, 1));
  auto second = b.spawn(m.read_chunk_async({scene_id, 0}, 1));
  auto parent = *m.acquire(scene);
  f.drain();
  check(f.input->opened == 1 && !second->ready() && m.chunk_bytes() == blob.size());
  a.request_stop();
  f.drain();
  check(first->ready() && !second->ready());
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(second->ready() && parent.ready() && f.input->opened == 1);
  {
    auto content = std::move(*second).get();
    check(content && content->view().size() == 14 && !content->slice(12, 3));
    auto hit = b.spawn(m.read_chunk_async({scene_id, 0}, 1));
    f.drain();
    auto cached = std::move(*hit).get();
    check(cached && cached->view().data() == content->view().data() && f.input->opened == 1);
    auto slice = content->slice(1, 4);
    m.trim_chunks();
    check(slice && slice->view().data() == content->view().data() + 1 &&
          m.chunk_bytes() == blob.size());
  }
  check(m.chunk_bytes() == 0);
  auto invalid = b.spawn(m.read_chunk_async({scene_id, 0}, 2));
  f.drain();
  check(std::move(*invalid).get().error() == error::unsupported);
}
void chunk_pressure(const buffer& blob, const buffer& manifest) {
  fixture f;

  f.input->loose = io::bytes::copy(blob);
  caors::manual_executor game{16}, data{16};
  caors::async_runtime host;
  asset::manager m{f.app.project()->reflection(),
                   f.app.project()->files(),
                   host.root_scope(),
                   caors::executor_ref{game},
                   caors::executor_ref{data},
                   sizeof(scene_record),
                   blob.size()};
  auto drain = [&] {
    for (int i = 0; i < 12; i++) {
      game.poll();
      data.poll();
      f.drain();
    }
  };
  check(bool(m.install_index(io::bytes::copy(manifest), *caors::sha256(manifest))));
  {
    auto held = [&] {
      auto first =
          host.root_scope().spawn(m.read_chunk_async({scene_id, 0}, 1), caors::executor_ref{game});
      drain();
      auto result = std::move(*first).get();
      check(bool(result));
      return result->slice(1, 1);
    }();
    check(held && m.chunk_bytes() == blob.size());
    auto updated = manifest;
    updated[8] = std::byte{2};
    updated[56] = std::byte{2};
    check(bool(m.install_index(io::bytes::copy(updated), *caors::sha256(updated))));
    auto next =
        host.root_scope().spawn(m.read_chunk_async({scene_id, 0}, 1), caors::executor_ref{game});
    drain();
    check(std::move(*next).get().error() == error::budget && f.input->opened == 1 &&
          held->view()[0] == blob[193]);
  }
  check(m.chunk_bytes() == 0);
  auto retried =
      host.root_scope().spawn(m.read_chunk_async({scene_id, 0}, 1), caors::executor_ref{game});
  drain();
  auto bytes = std::move(*retried).get();
  check(bytes && f.input->opened == 2);
  m.close();
  check(bytes->view().size() == 14 && host.drained());
  game.close();
  data.close();
}
caors::task<bool> observe_package(asset::package_open operation, asset::manager& m) {
  auto opened = co_await operation.observe();
  if (!opened || !(**opened))
    co_return false;
  co_return bool(m.install_package(***opened));
}
void package_sharing(const buffer& file, const buffer& registry,
                     asset::package_descriptor descriptor) {
  fixture f;
  auto& a = *f.app.project()->create_world();
  auto& b = *f.app.project()->create_world();
  f.input->loose = io::bytes::copy(file);
  f.input->gate = *b.next_frame();
  auto& m = f.manager();
  auto first = m.open_package("res://loose", descriptor, io::bytes::copy(registry));
  auto second = m.open_package("res://loose", descriptor, io::bytes::copy(registry));
  check(first && second);
  auto x = a.spawn(observe_package(*first, m));
  auto y = b.spawn(observe_package(*second, m));
  f.drain();
  check(f.input->opened == 1 && !y->ready());
  a.request_stop();
  f.drain();
  check(x->ready() && !y->ready());
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(y->ready() && std::move(*y).get());
  auto asset = *m.acquire(scene);
  f.drain();
  check(asset.ready() && f.input->opened == 1);
}
void packages(const buffer& blob, buffer registry) {
  fixture f;
  auto& w = *f.app.project()->create_world();
  auto& m = f.manager();
  constexpr std::string_view path = "package://0";
  std::memcpy(registry.data() + 152, path.data(), path.size());
  check(m.install_index(io::bytes::copy(registry), *caors::sha256(registry)).error() ==
        error::wrong_target);
  buffer file(192);
  auto put = [&](std::size_t pos, std::uint64_t value) {
    for (unsigned i = 0; i < 8; ++i)
      file[pos + i] = std::byte((value >> (8 * i)) & 255);
  };
  std::memcpy(file.data(), "GNPK", 4);
  put(4, 1);
  put(8, 192 + blob.size());
  put(16, 1);
  put(24, 192);
  std::copy_n(registry.begin() + 24, 32, file.begin() + 64);
  file[100] = std::byte{1};
  put(104, 192);
  put(112, blob.size());
  std::copy_n(registry.begin() + 112, 32, file.begin() + 120);
  std::copy_n(registry.begin() + 80, 32, file.begin() + 152);
  file.insert(file.end(), blob.begin(), blob.end());
  auto describe = [&] {
    auto hash = *caors::sha256(registry);
    std::copy(hash.begin(), hash.end(), file.begin() + 32);
    return asset::package_descriptor{file.size(), 192, *caors::sha256(std::span{file}.first(192))};
  };
  auto open = [&](asset::package_descriptor descriptor) {
    auto input = io::file_handle::memory(f.input->storage, io::bytes::copy(file));
    auto job = w.spawn(
        asset::package::open_async(std::move(input), descriptor, io::bytes::copy(registry)));
    f.drain();
    check(job && job->ready());
    return std::move(*job).get();
  };
  auto original = describe();
  package_sharing(file, registry, original);
  file[70] ^= std::byte{1};
  check(open(original).error() == error::corrupt);
  check(open(describe()).error() == error::wrong_target);
  file[70] ^= std::byte{1};
  put(104, UINT64_MAX);
  check(open(describe()).error() == error::bounds);
  put(104, 191);
  check(open(describe()).error() == error::bounds);
  put(104, 192);
  registry[8] = std::byte{2};
  check(open(original).error() == error::corrupt);
  registry[8] = std::byte{1};
  auto valid = open(describe());
  check(valid && m.install_package(std::move(*valid)));
  auto active = *m.acquire(scene);
  f.drain();
  check(active.ready() && active.try_snapshot()->revision() == 1 && f.input->opened == 0);

  // 在同一轮控制域操作中换包。旧读取已捕获原来的子区间。
  registry[8] = registry[56] = std::byte{2};
  auto second = open(describe());
  check(second && m.install_package(std::move(*second)));
  auto pinned = w.spawn(m.load_async(scene));
  f.drain();
  check(std::move(*pinned).get()->revision() == 2);
  registry[8] = registry[56] = std::byte{3};
  auto third = open(describe());
  registry[8] = registry[56] = std::byte{4};
  file.back() ^= std::byte{1};
  auto damaged = open(describe());
  check(third && damaged && m.install_package(std::move(*third)));
  auto old = w.spawn(m.load_async(scene));
  check(bool(m.install_package(std::move(*damaged))));
  auto latest = w.spawn(m.load_async(scene));
  f.drain();
  auto fixed = std::move(*old).get();
  check(fixed && fixed->revision() == 3 && std::move(*latest).get().error() == error::corrupt);
  check(active.status().current_revision == 2 && active.status().last_error->revision == 4);
  file.pop_back();
  check(open(original).error() == error::bounds);
  registry.resize(24);
  registry[8] = std::byte{5};
  registry[16] = std::byte{};
  check(bool(m.install_index(io::bytes::copy(registry), *caors::sha256(registry))));
  check(m.acquire(scene).error() == error::removed && active.status().state == phase::removed &&
        (*fixed)->revision == 1 && f.input->opened == 0);
}
void loose_assets() {
  auto blob = unhex("474e4c4101000000700000000000000000000000010000000100000001000000"
                    "000000000000000028c9b77fd4f14a07a84e1c8ac51d74aab46a50dafbd746a2"
                    "8f3c3a327e0f1705ce0000000000000070000000000000000200000000000000"
                    "720000000000000001000000000000007b7d0100000001000000000000000000"
                    "0000c0000000000000000e000000000000000e00000000000000d8560b7658c7"
                    "92bdded69837b055e2ed54708be6123b7bb4cc9fadf261ea091f000000000000"
                    "7b227265766973696f6e223a317d");
  auto manifest = unhex("474e4958010000000100000000000000010000000000000028c9b77fd4f14a07"
                        "a84e1c8ac51d74aab46a50dafbd746a28f3c3a327e0f17050100000000000000"
                        "0000000001000000ce00000000000000c91dcdb527c60ab5292f6172669e8f5c"
                        "1bd07fa924df7c4b660bcaffc26287883d472656b3f9201c8f3baa77ebfda8d9"
                        "1fd349c57907330e61fd7943b74091e80b000000000000007265733a2f2f6c6f"
                        "6f7365");
  {
    // GNLA 2 中同一 GUID 的变体 0 在解码前要求变体 1 驻留。
    auto cooked = blob;
    auto row = unhex("28c9b77fd4f14a07a84e1c8ac51d74aab46a50dafbd746a28f3c3a327e0f17050100000001000"
                     "0000100000001000000");
    cooked.insert(cooked.begin() + 114, row.begin(), row.end());
    cooked[4] = std::byte{2};
    cooked[36] = std::byte{1};
    cooked[72] = std::byte{254};
    cooked[96] = std::byte{162};
    cooked[178] = std::byte{240};
    auto registry = manifest;
    registry[72] = std::byte{254};
    auto physical = *caors::sha256(cooked);
    auto logical = unhex("81d3238103016b7ead9d7f6b17fffd9f616396549bca871edaeeac628e257735");
    std::copy(physical.begin(), physical.end(), registry.begin() + 80);
    std::copy(logical.begin(), logical.end(), registry.begin() + 112);
    fixture test;
    test.input->loose = io::bytes::copy(cooked);
    auto& assets = test.manager();
    check(bool(assets.install_index(io::bytes::copy(registry), *caors::sha256(registry))));
    check(bool(assets.set_source(scene_id,
                                 {test.type(), 1, "res://second", 512, asset::encoding::json, 1})));
    auto parent = *assets.acquire(scene);
    test.drain();
    check(parent.ready() && test.input->opened == 2 && !assets.evict(scene_id, 1));
    parent.reset();
    check(assets.evict(scene_id) && assets.evict(scene_id, 1));
    auto expected = asset::read_index(io::bytes::copy(registry), *caors::sha256(registry))
                        ->rows.begin()
                        ->second;
    cooked[150] = std::byte{2};
    expected.expected->physical = *caors::sha256(cooked);
    check(asset::read_loose(io::bytes::copy(cooked), scene_id, expected).error() == error::corrupt);
    cooked[39] = std::byte{1};
    check(asset::read_loose(io::bytes::copy(cooked), scene_id, expected).error() == error::bounds);
  }
  packages(blob, manifest);
  shared_chunk(blob, manifest);
  chunk_pressure(blob, manifest);
  auto index = asset::read_index(io::bytes::copy(manifest), *caors::sha256(manifest));
  check(index && index->rows.size() == 1);
  auto target = index->rows.begin()->second;
  auto open = [&](const buffer& b) {
    return asset::read_loose(io::bytes::copy(b), scene_id, target);
  };
  auto content = open(blob);
  check(content && content->metadata.view().size() == 2 && content->payload.view().size() == 14);
  for (auto pos : {4, 12, 20, 24, 28, 36, 104, 122}) {
    auto bad = blob;
    bad[pos] = std::byte{9};
    check(open(bad).error() == error::unsupported);
  }
  for (auto pos : {32, 40, 56}) {
    auto bad = blob;
    bad[pos] ^= std::byte{1};
    check(open(bad).error() == error::wrong_target);
  }
  for (auto pos : {79, 95, 103, 130, 137, 145, 153}) {
    auto bad = blob;
    bad[pos] = std::byte{255};
    check(open(bad).error() == error::bounds);
  }
  auto mismatch = blob;
  mismatch[24] = std::byte{2};
  check(open(mismatch).error() == error::wrong_target);
  auto truncated = blob;
  truncated.pop_back();
  check(open(truncated).error() == error::bounds);
  auto overlap = blob;
  overlap[130] = std::byte{185};
  check(open(overlap).error() == error::bounds);
  auto padded = blob;
  padded[191] = std::byte{1};
  check(open(padded).error() == error::corrupt);
  target.expected->physical = *caors::sha256(padded);
  check(bool(open(padded)));
  padded.back() ^= std::byte{1};
  target.expected->physical = *caors::sha256(padded);
  check(open(padded).error() == error::corrupt);
  target.expected->physical = *caors::sha256(blob);
  target.expected->logical = {};
  check(open(blob).error() == error::corrupt);

  fixture f;
  auto& m = f.manager();
  auto install = [&](const buffer& b) {
    return m.install_index(io::bytes::copy(b), *caors::sha256(b));
  };
  auto other = blob;
  other[32] = std::byte{1};
  f.input->loose = io::bytes::copy(blob);
  f.input->other = io::bytes::copy(other);
  buffer second(manifest.begin() + 24, manifest.end());
  second[40] = std::byte{1};
  auto hash = *caors::sha256(other);
  std::copy(hash.begin(), hash.end(), second.begin() + 56);
  constexpr std::string_view path = "other";
  std::memcpy(second.data() + second.size() - path.size(), path.data(), path.size());
  manifest[16] = std::byte{2};
  manifest.insert(manifest.end(), second.begin(), second.end());
  check(bool(install(manifest)));
  auto& w = *f.app.project()->create_world();
  auto a = w.spawn(m.load_async(scene));
  auto b = w.spawn(m.load_async(scene));
  auto c = w.spawn(m.load_async(scene));
  auto d = w.spawn(m.load_async(scene, 1));
  f.drain();
  check(a->ready() && b->ready() && c->ready() && d->ready() && f.input->opened == 2);
  auto first = std::move(*a).get();
  auto alt = std::move(*d).get();
  check(first && alt && first->profile() == 0 && alt->profile() == 1 && first->get() != alt->get());
  check(first->get() == std::move(*b).get()->get() && first->get() == std::move(*c).get()->get());
  auto active = *m.acquire(scene);
  auto removed = *m.acquire(scene, 1);
  check(install(manifest).error() == error::stale);
  manifest[8] = std::byte{2};
  check(m.install_index(io::bytes::copy(manifest), {}).error() == error::corrupt);
  auto cut = manifest;
  cut.pop_back();
  check(install(cut).error() == error::bounds);
  auto bad = manifest;
  bad[56] = std::byte{2};
  bad[manifest.size() - second.size() + 40] = std::byte{};
  check(install(bad).error() == error::invalid);
  bad = manifest;
  bad[56] = std::byte{2};
  bad[manifest.size() - second.size() + 56] ^= std::byte{1};
  check(install(bad).error() == error::stale);
  f.drain();
  check(f.input->opened == 2 && active.ready() && removed.ready());
  manifest.resize(manifest.size() - second.size());
  manifest[16] = std::byte{1};
  check(bool(install(manifest)));
  check(removed.status().state == phase::removed && (*alt)->revision == 1 &&
        !m.find_resident(scene, 1));
  manifest[8] = std::byte{3};
  manifest[56] = std::byte{2};
  manifest[80] ^= std::byte{1};
  check(bool(install(manifest)));
  f.drain();
  check(active.status().last_error->reason == error::corrupt &&
        active.try_snapshot()->get() == first->get() && f.input->opened == 3);
  manifest[8] = std::byte{4};
  manifest[56] = std::byte{3};
  manifest[80] ^= std::byte{1};
  check(bool(install(manifest)));
  f.drain();
  check(active.try_snapshot()->revision() == 3 && first->revision() == 1 &&
        !active.status().last_error && f.input->opened == 4);
}
struct project_record {
  int revision{};
};
constexpr auto project_type =
    caors::stable_type_id::literal("8729e6db-68fe-4284-b46c-fa0973b87749");
std::optional<project_record> decode_project(const reflection_generation& generation,
                                             std::span<const std::byte> bytes,
                                             asset::encoding format) {
  auto plan = generation.plan<project_record>();
  if (!plan || format != asset::encoding::json || bytes.empty())
    return {};
  auto reader = caors::serialization::json::open_reader(
      *plan, std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  project_record value;
  if (!reader ||
      !plan->restore_into(caors::meta::make_any_ref(plan->root_type(), value), (*reader)->root()))
    return {};
  return value;
}
void project_loader() {
  namespace ser = caors::serialization;
  fixture f([](caors::meta::registry_builder& builder) {
    return !builder.type<project_record>(project_type)
                .property<&project_record::revision>("revision")(ser::field{.required = true})
                .capability<asset::loader>(
                    {asset::loader_ops::reflected<project_record, decode_project>()})
                .metadata(ser::record{})
                .commit()
                .failed();
  });
  auto active = f.app.project()->reflection();
  check(active->plan<project_record>() && active->loaders.find(project_type));
  check(!active->description_schemas.contains(project_type));
  auto unrelated = build_generation();
  check(unrelated && !unrelated->loaders.find(project_type) &&
        !unrelated->plans.find(active->registry.resolve<project_record>()));
  auto& manager = f.manager();
  check(bool(manager.set_source(scene_id, {project_type, 1, "res://second", 1024})));
  auto handle = manager.acquire(asset::ref<project_record>{scene_id});
  check(bool(handle));
  f.drain();
  auto first = handle->try_snapshot();
  check(first && (*first)->revision == 2);
  // 操作表的原生类型与登记类型不符，整代拒绝发布，原项目仍能继续加载。
  struct mismatch {
    int revision{};
  };
  auto failed = build_generation([](caors::meta::registry_builder& builder) {
    return !builder.type<mismatch>(project_type)
                .property<&mismatch::revision>("revision")(ser::field{})
                .capability<asset::loader>(
                    {asset::loader_ops::reflected<project_record, decode_project>()})
                .metadata(ser::record{})
                .commit()
                .failed();
  });
  check(!failed && active == f.app.project()->reflection());
  check(bool(manager.set_source(scene_id, {project_type, 2, "res://first", 1024})));
  f.drain();
  auto second = handle->try_snapshot();
  check(second && (*second)->revision == 1 && (*first)->revision == 2);
}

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
  check(generation->loaders.find(caors::type_id_of<mesh>()) &&
        generation->loaders.find(caors::type_id_of<texture>()));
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
    auto retry = *m.acquire(scene);
    auto loading = retry.status();
    check(loading.state == phase::loading && loading.current_revision == 2 &&
          loading.target_revision == 3 && loading.target_attempt > report.target_attempt &&
          loading.last_error && loading.last_error->attempt == report.target_attempt);
    f.drain();
    auto retried = survivor.status();
    check(retried.state == phase::failed && retried.last_error &&
          retried.last_error->attempt == loading.target_attempt &&
          retried.publication == report.publication && retried.current_revision == 2);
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
  check(survivor.status().state == phase::closed && !survivor.ready() &&
        !survivor.status().target_revision && !survivor.status().target_attempt);
  check(!generation.expired() && (*retained)->revision == 2);
#if !CAORS_PLATFORM_WEB
  std::jthread late([h = std::move(survivor), s = std::move(retained)]() mutable {
    check(!h.try_snapshot() && (*s)->revision == 2);
    h.reset();
    s.reset();
  });
  late.join();
#else
  retained.reset();
#endif
  check(generation.expired());
}
struct load_capture {
  std::shared_ptr<caors::trace_buffer> buffer;
  caors::capture_id session;
  explicit load_capture(asset::manager& m, std::size_t capacity = 64)
      : buffer(std::make_shared<caors::trace_buffer>(capacity)), session(buffer->start()) {
    check(bool(session));
    m.set_load_trace(buffer, session);
  }
  std::vector<caors::captured_event> events() const {
    std::vector<caors::captured_event> result(buffer->snapshot(session, {}));
    check(buffer->snapshot(session, result) == result.size());
    return result;
  }
  std::vector<caors::captured_event> finish(asset::manager& m) {
    m.set_load_trace();
    check(buffer->stop(session) && !buffer->dropped());
    auto result = events();
    for (auto& e : result)
      check(!e.incomplete && e.session == session && e.context.trace && e.context.correlation);
    return result;
  }
};
#if !CAORS_PLATFORM_WEB
void trace_background() {
  fixture f(nullptr, {.background_threads = 2});
  auto& m = f.manager();
  load_capture capture(m);
  f.set(1, "first");
  auto request = f.app.project()->create_world()->spawn(m.load_async(scene));
  check(bool(request));
  while (!request->ready())
    f.app.poll();
  check(bool(std::move(*request).get()));
  auto events = capture.finish(m);
  bool decoded = false, published = false;
  for (auto& e : events) {
    if (e.name() == "asset.decode")
      decoded = e.first_thread != std::this_thread::get_id() && e.first_thread == e.last_thread;
    if (e.name() == "asset.published")
      published = e.first_thread == std::this_thread::get_id();
  }
  check(decoded && published);
}
#endif
void trace_projects() {
  fixture a, b;
  load_capture capture(a.manager());
  b.manager().set_load_trace(capture.buffer, capture.session);
  a.set(1, "first");
  b.set(1, "first");
  auto x = a.manager().acquire(scene), y = b.manager().acquire(scene);
  a.drain();
  b.drain();
  check(x && y && x->ready() && y->ready());
  b.manager().set_load_trace();
  auto events = capture.finish(a.manager());
  std::vector<std::uint64_t> traces;
  for (auto& e : events)
    if (e.name() == "asset.production") {
      check(e.context.correlation == x->try_snapshot()->attempt() &&
            e.context.correlation == y->try_snapshot()->attempt());
      traces.push_back(e.context.trace);
    }
  check(traces.size() == 2 && traces[0] != traces[1]);
}
void trace_boundaries() {
  fixture f;
  auto& m = f.manager();
  auto& world = *f.app.project()->create_world();
  f.input->gate = *world.next_frame();
  f.set(1, "delayed");
  load_capture capture(m);
  auto pending = world.spawn(m.load_async(scene));
  f.drain();
  check(pending && !pending->ready() && capture.buffer->stop(capture.session));
  auto old = capture.events();
  check(!old.empty() && old.front().incomplete);
  capture.session = capture.buffer->start();
  m.set_load_trace(capture.buffer, capture.session);
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(pending->ready() && std::move(*pending).get() && capture.events().empty());
  check(capture.buffer->dropped() && capture.buffer->stop(capture.session));

  load_capture failed(m);
  f.set(2, "bad");
  {
    auto abandoned = m.load_async(scene);
  }
  auto observer = world.spawn(m.load_async(scene));
  f.drain();
  check(observer && observer->ready() && !std::move(*observer).get());
  auto events = failed.finish(m);
  auto count = [&](std::string_view name) {
    return std::count_if(events.begin(), events.end(), [&](auto& e) { return e.name() == name; });
  };
  check(count("asset.failed") == 1 && count("asset.published") == 0 &&
        count("asset.wait.abandoned") == 1 && count("asset.wait.failed") == 1);
  load_capture full(m, 1);
  f.set(3, "second");
  auto current = m.acquire(scene);
  f.drain();
  check(current && current->ready() && full.buffer->dropped() && full.buffer->stop(full.session));
  m.set_load_trace();
  auto dropped = full.buffer->dropped();
  f.set(4, "first");
  f.drain();
  check(current->status().current_revision == 4 && full.buffer->dropped() == dropped);
}
void out_of_order(bool remove) {
  fixture f;
  auto& m = f.manager();
  auto& a = *f.app.project()->create_world();
  auto& b = *f.app.project()->create_world();
  f.input->gate = *b.next_frame();
  f.set(1, "delayed");
  load_capture capture(m);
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
  auto events = capture.finish(m);
  auto published = current.try_snapshot()->attempt();
  int late = 0, success = 0;
  for (auto& e : events) {
    if (e.name() == "asset.published") {
      check(e.context.correlation == published);
      ++success;
    }
    if (e.name() == "asset.superseded") {
      check(e.context.correlation == s->attempt() && s->attempt() != published);
      ++late;
    }
  }
  check(late == 1 && success == 1);
  check(m.remove(scene_id) && !current.status().target_revision &&
        !current.status().target_attempt && !current.ready() && !m.find_resident(scene) &&
        (*s)->revision == 1);
}
void publication() {
  fixture f;
  auto& m = f.manager();
  auto& world = *f.app.project()->create_world();
  f.input->gate = *world.next_frame();
  f.set(1, "first");
  auto h = *m.acquire(scene);
  f.drain();
  auto initial = h.status();
  check(initial.publication && initial.current_revision == 1);
  f.set(2, "delayed");
  auto pending = world.spawn(m.load_async(scene));
  f.drain();
  f.set(3, "bad");
  f.drain();
  auto failed = h.status();
  check(failed.publication == initial.publication && failed.current_revision == 1 &&
        failed.last_error && failed.last_error->revision == 3);
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  auto fixed = std::move(*pending).get();
  check(fixed && fixed->attempt() < failed.last_error->attempt &&
        h.status().last_error->attempt == failed.last_error->attempt);
  f.set(4, "second");
  auto loading = h.status();
  check(loading.state == phase::loading && loading.current_revision == 1 &&
        loading.target_revision == 4 && loading.target_attempt > failed.target_attempt &&
        loading.last_error && loading.last_error->attempt == failed.target_attempt &&
        failed.target_revision == 3 && failed.target_attempt == failed.last_error->attempt);
  f.drain();
  check(!h.status().last_error && h.status().publication == initial.publication + 1 &&
        h.status().current_revision == 4);
  auto snapshot = h.try_snapshot();
  check(snapshot && snapshot->attempt() == loading.target_attempt &&
        h.status().target_attempt == loading.target_attempt && h.status().target_revision == 4);
#if !CAORS_PLATFORM_WEB
  std::atomic_bool start{};
  std::jthread release([&start, lease = std::move(h)]() mutable {
    while (!start.load())
      std::this_thread::yield();
    check(lease.try_snapshot()->revision() == 4);
    lease.reset();
  });
  start = true;
  auto evicted = m.evict(scene_id);
  release.join();
  check(evicted || m.evict(scene_id));
#else
  h.reset();
  check(m.evict(scene_id));
#endif
  auto rebuilt = *m.acquire(scene);
  f.drain();
  check(rebuilt.status().target_attempt == rebuilt.try_snapshot()->attempt() &&
        rebuilt.try_snapshot()->attempt() > snapshot->attempt() && (*snapshot)->revision == 2 &&
        rebuilt.status().publication == initial.publication + 2);
}
// 用真实的手动执行器分开 IO、解码和发布。时钟只驱动测试，不改变生产调度。
void controlled_load() {
  fixture f;
  caors::manual_executor game{16}, data{16};
  caors::async_runtime host;
  asset::manager m{f.app.project()->reflection(), f.app.project()->files(),  host.root_scope(),
                   caors::executor_ref{game},     caors::executor_ref{data}, 1024};
  load_capture capture(m);
  auto& scope = host.root_scope();
  auto cancelled = scope.make_child();
  auto gate = caors::make_completion<void>(scope);
  check(bool(gate));
  f.input->gate = std::move(gate->second);
  check(bool(m.set_source(scene_id, {f.type(), 1, "res://delayed", 512})));
  auto& clock = f.input->clock.emplace(files::timing{});
  auto join = [&](caors::scope& owner) {
    return owner.spawn(m.load_async(scene), caors::executor_ref{game});
  };
  auto pump = [&] {
    while (game.poll()) {
    }
  };
  // 0 ms 加入，1 ms 开始读取，2 ms 再加入一个等待者。
  const int ab = clock.now;
  auto first = join(scope);
  auto second = join(cancelled);
  check(first && second);
  clock.now = 1;
  pump();
  check(f.input->opened == 1 && !first->ready() && !second->ready());
  clock.now = 2;
  const int c = clock.now;
  auto third = join(scope);
  pump();
  check(third && !third->ready());
  // 3 ms 取消只结束 B，9 ms 允许 IO 继续。
  clock.now = 3;
  cancelled.request_cancel();
  pump();
  check(second->ready() && !first->ready() && !third->ready() && !data.poll());
  check(clock.now - ab == 3 && clock.finished == -1);
  auto active = capture.events();
  check(std::any_of(active.begin(), active.end(),
                    [](auto& e) { return e.name() == "asset.io.open" && e.incomplete; }));
  clock.now = 9;
  check(bool(gate->first.try_set_value()));
  pump();
  check(!m.find_resident(scene) && clock.finished - clock.accepted == 8);
  // 12 ms 在数据域完成一次解码，20 ms 才推进发布。
  clock.now = 12;
  check(data.poll() == 1 && !m.find_resident(scene));
  const int candidate = clock.now;
  auto waiting = capture.events();
  check(std::any_of(waiting.begin(), waiting.end(),
                    [](auto& e) { return e.name() == "asset.candidate"; }));
  check(std::none_of(waiting.begin(), waiting.end(),
                     [](auto& e) { return e.name() == "asset.published"; }));
  check(!first->ready() && !third->ready());
  clock.now = 20;
  pump();
  check(first->ready() && third->ready() && m.find_resident(scene));
  auto x = std::move(*first).get(), y = std::move(*third).get();
  check(x && y && x->attempt() == y->attempt() && f.input->opened == 1);
  check(clock.now - candidate == 8 && clock.now - ab == 20 && clock.now - c == 18);
  auto events = capture.finish(m);
  std::map<std::uint64_t, std::string_view> waiters;
  int reads = 0, decodes = 0, publications = 0, candidates = 0, productions = 0;
  check(!events.empty());
  for (auto& event : events) {
    auto ctx = event.context;
    check(ctx.trace == events.front().context.trace && ctx.correlation == x->attempt());
    auto name = event.name();
    check(ctx.parent == (name == "asset.production" || name == "asset.published" ? 0u
                         : name.starts_with("asset.io.")                         ? 2u
                                                                                 : 1u));
    if (name == "asset.wait")
      check(waiters.emplace(ctx.span, "").second);
    if (name.starts_with("asset.wait.")) {
      check(waiters.contains(ctx.span) && waiters.at(ctx.span).empty());
      waiters[ctx.span] = name;
    }
    reads += name == "asset.read";
    decodes += name == "asset.decode";
    productions += name == "asset.production";
    publications += name == "asset.published";
    candidates += name == "asset.candidate";
  }
  check(reads == 1 && decodes == 1 && publications == 1 && candidates == 1 && productions == 1);
  check(waiters.size() == 3 && waiters.begin()->second == "asset.wait.ready" &&
        std::next(waiters.begin())->second == "asset.wait.cancelled" &&
        waiters.rbegin()->second == "asset.wait.ready");
  m.close();
  game.close();
  data.close();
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
  load_capture capture(m);
  auto first = *m.acquire(scene);
  asset::ref<scene_record> second{another};
  auto rejected = *m.acquire(second);
  check(rejected.status().last_error->reason == error::busy);
  drain();
  check(first.ready() && !rejected.ready());
  auto events = capture.finish(m);
  check(std::count_if(events.begin(), events.end(), [&](auto& e) {
          return e.name() == "asset.rejected" &&
                 e.context.correlation == rejected.status().last_error->attempt;
        }) == 1);
  check(bool(m.set_source(scene_id, {f.type(), 2, "res://second", 512})));
  drain();
  check(first.status().last_error->reason == error::budget &&
        first.status().current_revision == 1 && f.input->opened == 1);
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
using asset::binding;
using asset::requirement;
using asset::stage;
struct graph_fixture : fixture {
  asset::dependency dep(asset::variant profile, binding owner,
                        requirement need = requirement::required,
                        stage when = stage::before_decode) {
    return {{scene_id, profile}, type(), need, owner, when};
  }
  asset::result<void> put(asset::variant profile, std::uint64_t revision,
                          std::vector<asset::dependency> deps = {}, std::string path = "first") {
    asset::source source{type(), revision, "res://" + path, 1024};
    source.profile = profile;
    source.dependencies = std::move(deps);
    return manager().set_source(scene_id, std::move(source));
  }
};
void waits() {
  graph_fixture f;
  auto& m = f.manager();
  check(!f.put(0, 1, {f.dep(1, binding::live, requirement::reference, stage::deferred)}));
  check(!f.put(0, 1, {f.dep(1, binding::pinned, requirement::required, stage::deferred)}));
  check(!f.put(0, 1, {f.dep(1, binding::pinned), f.dep(1, binding::live)}));
  check(bool(f.put(0, 1, {f.dep(1, binding::identity, requirement::reference, stage::deferred)})));
  check(bool(f.put(1, 1, {f.dep(0, binding::identity, requirement::reference, stage::deferred)})));
  auto a = *m.acquire(scene);
  f.drain();
  check(a.ready() && f.input->opened == 1);
  auto b = *m.acquire(scene, 1);
  f.drain();
  check(b.ready() && f.input->opened == 2);
  // 同时在途的两个新目标跨阶段互等，均须结束，且旧版本仍可读。
  check(bool(f.put(0, 2, {f.dep(1, binding::identity)})));
  check(
      bool(f.put(1, 2, {f.dep(0, binding::pinned, requirement::required, stage::before_publish)})));
  f.drain();
  check(a.status().last_error && a.status().last_error->reason == error::wait_cycle &&
        b.status().last_error && b.status().last_error->reason == error::wait_cycle);
  check(a.try_snapshot()->revision() == 1 && b.try_snapshot()->revision() == 1);
  check(bool(f.put(0, 3,
                   {f.dep(0, binding::identity, requirement::optional_skip),
                    f.dep(9, binding::pinned, requirement::optional_skip)})));
  f.drain();
  check(a.try_snapshot()->revision() == 3 && !a.status().last_error);
  check(bool(f.put(0, 4, {f.dep(9, binding::pinned)})));
  f.drain();
  check(a.status().last_error->reason == error::missing);
  check(bool(f.put(0, 5, {f.dep(0, binding::identity)})));
  f.drain();
  check(a.status().last_error->reason == error::wait_cycle);
}
void retention() {
  graph_fixture f;
  auto& m = f.manager();
  check(bool(f.put(0, 1)));
  check(bool(f.put(1, 1, {f.dep(0, binding::live)})));
  auto b = *m.acquire(scene, 1);
  f.drain();
  auto a = *m.acquire(scene);
  check(b.ready() && a.status().demand == 2);
  for (auto mode : {binding::live, binding::pinned}) {
    check(bool(f.put(0, mode == binding::live ? 2 : 3, {f.dep(1, mode)})));
    f.drain();
    check(a.status().last_error && a.status().last_error->reason == error::retention_cycle);
    check(a.try_snapshot()->revision() == 1 && b.status().demand == 1);
  }
  auto old = b.try_snapshot();
  check(bool(f.put(1, 2)));
  f.drain();
  check(b.try_snapshot()->revision() == 2 && a.status().demand == 2);
  check(bool(f.put(0, 4, {f.dep(1, binding::pinned)})));
  f.drain();
  check(a.try_snapshot()->revision() == 4 && !a.status().last_error);
  b.reset();
  check(m.evict(scene_id, 1) && m.resident_bytes() == 3 * sizeof(scene_record));
#if !CAORS_PLATFORM_WEB
  std::thread release([pin = std::move(old)]() mutable { pin.reset(); });
  release.join();
#else
  old.reset();
#endif
  check(a.status().demand == 1 && m.resident_bytes() == 2 * sizeof(scene_record));
  a.reset();
  check(m.evict(scene_id) && m.resident_bytes() == 0);
}
void changed_session() {
  graph_fixture f;
  auto& m = f.manager();
  auto& w = *f.app.project()->create_world();
  f.input->gate = *w.next_frame();
  check(bool(f.put(0, 1, {f.dep(1, binding::pinned)}, "delayed")));
  auto parent = *m.acquire(scene);
  f.drain();
  auto empty = unhex("474e49580100000001000000000000000000000000000000");
  check(bool(m.install_index(io::bytes::copy(empty), *caors::sha256(empty))));
  check(bool(f.put(1, 1)));
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(!parent.ready() && parent.status().last_error &&
        parent.status().last_error->reason == error::stale && f.input->opened == 1);
  auto retry = *m.acquire(scene);
  f.drain();
  check(retry.ready() && parent.ready());
}
void distinct_attempts() {
  graph_fixture f;
  auto& m = f.manager();
  auto& w = *f.app.project()->create_world();
  f.input->gate = *w.next_frame();
  // A 等 B1，B2 等 A。两个 B 是不同操作，最终固定版本链无环。
  check(bool(f.put(1, 1, {}, "delayed")));
  check(bool(f.put(0, 1, {f.dep(1, binding::pinned)})));
  auto a = *m.acquire(scene);
  f.drain();
  check(f.input->opened == 2 && !a.ready());
  check(bool(f.put(1, 2, {f.dep(0, binding::pinned)})));
  auto b = *m.acquire(scene, 1);
  f.drain();
  check(b.status().state == phase::loading && !a.ready());
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(a.ready() && b.ready() && b.try_snapshot()->revision() == 2);
  a.reset();
  check(m.evict(scene_id) && m.resident_bytes() == 3 * sizeof(scene_record));
  b.reset();
  check(m.evict(scene_id, 1) && m.resident_bytes() == 0);
}
void deferred_live() {
  graph_fixture f;
  auto& m = f.manager();
  auto& w = *f.app.project()->create_world();
  f.input->gate = *w.next_frame();
  check(bool(f.put(1, 1, {}, "delayed")));
  check(bool(f.put(0, 1, {f.dep(1, binding::live, requirement::optional_skip, stage::deferred)})));
  auto parent = *m.acquire(scene);
  f.drain();
  check(parent.ready() && f.input->opened == 2 && !m.find_resident(scene, 1));
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(m.find_resident(scene, 1) && !m.evict(scene_id, 1));
  check(bool(m.remove(scene_id, 1)));
  check(bool(f.put(1, 2, {f.dep(0, binding::pinned)})));
  auto replacement = *m.acquire(scene, 1);
  f.drain();
  check(replacement.ready() && replacement.status().demand == 1);
}
void removed_during_prepare(requirement need) {
  graph_fixture f;
  auto& m = f.manager();
  auto& w = *f.app.project()->create_world();
  f.input->gate = *w.next_frame();
  check(bool(f.put(1, 1)));
  check(bool(f.put(2, 1, {}, "delayed")));
  check(bool(f.put(0, 1, {f.dep(1, binding::live, need), f.dep(2, binding::identity)})));
  auto parent = *m.acquire(scene);
  auto child = *m.acquire(scene, 1);
  f.drain();
  check(child.ready() && child.status().demand == 2 && !parent.ready() && f.input->opened == 3);
  check(bool(m.remove(scene_id, 1)));
  check(bool(f.put(1, 2)));
  check(f.app.tick(simulation_clock::seconds{0}));
  f.drain();
  check(child.status().demand == 1 && !m.find_resident(scene, 1) && f.input->opened == 3);
  if (need == requirement::required)
    check(!parent.ready() && parent.status().last_error &&
          parent.status().last_error->reason == error::removed);
  else
    check(parent.ready() && !parent.status().last_error);
  parent.reset();
  m.collect();
  check(m.resident_bytes() == 0);
}
void dependency_shutdown() {
  graph_fixture f;
  auto& w = *f.app.project()->create_world();
  f.input->gate = *w.next_frame();
  check(bool(f.put(1, 1, {}, "delayed")));
  check(bool(f.put(0, 1, {f.dep(1, binding::live)})));
  auto parent = *f.manager().acquire(scene);
  f.drain();
  check(f.input->opened == 2 && parent.status().state == phase::loading);
  auto child = *f.manager().acquire(scene, 1);
  check(child.status().demand == 2);
  f.app.request_stop();
  f.drain();
  check(f.app.phase() == application_phase::stopped && parent.status().state == phase::closed &&
        child.status().demand == 1);
}
void shutdown() {
  fixture f;
  load_capture capture(f.manager());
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
  check(capture.buffer->stop(capture.session) && !capture.buffer->dropped());
  auto events = capture.events();
  check(std::none_of(events.begin(), events.end(), [](auto& e) { return e.incomplete; }));
  check(std::count_if(events.begin(), events.end(),
                      [](auto& e) { return e.name() == "asset.closed"; }) == 1);
}
}
int main() {
  world_binding();
  waits();
  retention();
  changed_session();
  distinct_attempts();
  deferred_live();
  removed_during_prepare(requirement::required);
  removed_during_prepare(requirement::optional_skip);
  dependency_shutdown();
  loose_assets();
  catalog_checks();
  project_loader();
  binary_reload();
  residency();
  out_of_order(false);
  out_of_order(true);
  publication();
  controlled_load();
  trace_boundaries();
  trace_projects();
#if !CAORS_PLATFORM_WEB
  trace_background();
#endif
  pressure();
  shutdown();
}
