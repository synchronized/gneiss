// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/application.hpp"
#include "identity.hpp"
#include "writer.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <source_location>

namespace {
using namespace gneiss;
using namespace gneiss::asset::tools;
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok) {
    std::cerr << "构建检查失败 " << at.line() << std::endl;
    std::abort();
  }
}
outcome<int> seed(const int& x) { return x; }
outcome<int> add(const int&, const int& a, const int& b) { return a + b; }
outcome<int> take(const int&, int&& x) { return x + 1; }
outcome<int> wrong(const int&, const double&) { return 0; }
void graphs() {
  pipeline<int> graph;
  auto root = graph.add(seed);
  auto sum = graph.add(add, {root, root});
  auto plan = graph.resolve<int>(sum);
  check(plan && *plan->run(5) == 10 && *plan->run(7) == 14);
  auto bad = graph.add(wrong, {sum});
  check(graph.resolve<int>(bad).error() == problem::wrong_type);
  pipeline<int> cycle;
  cycle.add(take, {1});
  cycle.add(take, {0});
  check(cycle.resolve<int>(1).error() == problem::cycle);
  pipeline<int> consume;
  consume.add(seed);
  consume.add(take, {0});
  consume.add(add, {0, 1});
  check(consume.resolve<int>(2).error() == problem::shared_consume);
  pipeline<int> absent;
  absent.add(take);
  check(absent.resolve<int>(0).error() == problem::missing_port);
}
constexpr auto a = caors::guid::literal("ce35e20a-403d-4421-aa04-0183534c024a");
constexpr auto b = caors::guid::literal("c3473543-78d3-43c2-9cd3-107ac472d52a");
constexpr auto c = caors::guid::literal("e5671463-c434-4476-ac6e-06f19a80f739");
void sidecars() {
  namespace fs = std::filesystem;
  std::vector<std::string> keys{"scene", "mesh.1", "mesh.2"};
  auto before = reconcile({}, keys);
  check(bool(before));
  auto encoded = encode_identities(*before);
  check(parse_identities(encoded) == *before && !parse_identities(encoded + "junk"));
  std::reverse(keys.begin(), keys.end());
  check(*reconcile(*before, keys) == *before);
  keys[0] = "mesh.3";
  auto after = reconcile(*before, keys);
  check(after && after->entries.at("mesh.2").removed &&
        after->entries.at("mesh.1") == before->entries.at("mesh.1") &&
        after->entries.at("mesh.3").asset != before->entries.at("mesh.2").asset);
  keys[0] = "mesh.2";
  check(!reconcile(*after, keys));
  keys[0] = "mesh.1";
  check(!reconcile(*after, keys));
  auto base = fs::current_path() / before->source.string();
  check(fs::create_directory(base));
  auto meta = base / "scene.meta";
  auto log = base / "scene.meta.pending";
  check(stage_identity(meta, {}, *before) && !fs::exists(meta) && fs::exists(log));
  check(recover_identity(meta) && !fs::exists(log));
  check(stage_identity(meta, *before, *after));
  auto put = [&](const std::string& text) {
    std::ofstream out(meta, std::ios::binary);
    out << text;
    out.close();
    check(bool(out));
  };
  put("unknown");
  check(!recover_identity(meta) && fs::exists(log) && fs::file_size(meta) == 7);
  put(encoded);
  check(recover_identity(meta) && !fs::exists(log));
  check(!stage_identity(meta, *before, *after));
  auto next = reconcile(*after, std::span<const std::string>{});
  check(next && stage_identity(meta, *after, *next));
  // 模拟已完成替换但尚未删除日志。
  put(encode_identities(*next));
  check(recover_identity(meta) && !fs::exists(log));
  check(fs::remove(meta) && fs::remove(base));
}
void mixed_bundle() {
  application app;
  check(app.start() == start_result::ready);
  auto& w = *app.project()->create_world();
  auto& m = app.project()->assets();
  auto generation = app.project()->reflection();
  auto material = generation->registry.resolve<physics_material>().stable_id();
  cooker tool{generation};
  std::vector<source_input> inputs{{caors::guid::v5(a, "source"),
                                    a,
                                    R"({"revision":12})",
                                    {{{b, 4},
                                      material,
                                      asset::requirement::required,
                                      asset::binding::pinned,
                                      asset::stage::before_publish}}},
                                   {caors::guid::v5(b, "source"),
                                    b,
                                    R"({"friction":0.5,"restitution":0.25,"density":1000.0})",
                                    {},
                                    kind::material}};
  auto drain = [&] {
    for (int i = 0; i < 40; ++i)
      app.poll();
  };
  auto install = [&](std::uint64_t revision, asset::encoding format) {
    auto built = tool.cook(inputs, recipe{{4}, {}, {format}}, revision);
    check(bool(built));
    auto opened = w.spawn(
        asset::package::open_async(io::file_handle::memory(app.storage().state(), built->packed),
                                   built->descriptor, built->packed_index));
    drain();
    check(opened && opened->ready());
    auto result = std::move(*opened).get();
    check(result && m.install_package(*result));
  };
  install(1, asset::encoding::messagepack);
  auto parent = *m.acquire(asset::ref<scene_record>{a}, 4);
  drain();
  auto old = m.find_resident(asset::ref<physics_material>{b}, 4);
  check(parent.ready() && old && (*old)->density == 1000 && (*old)->restitution == 0.25f);
  check(m.acquire(asset::ref<scene_record>{b}, 4).error() == asset::error::type_mismatch);
  auto bad = inputs;
  bad[0].dependencies[0].type = generation->registry.resolve<scene_record>().stable_id();
  check(tool.cook(bad, recipe{{4}}, 2).error() == problem::wrong_type);
  for (auto text : {R"({"friction":-1.0,"restitution":0.0,"density":1000.0})",
                    R"({"friction":0.0,"restitution":1.1,"density":1000.0})",
                    R"({"friction":0.0,"restitution":0.0,"density":0.0})",
                    R"({"friction":0.0,"restitution":0.0})",
                    R"({"friction":0.0,"restitution":0.0,"density":1.0,"extra":true})"}) {
    inputs[1].json = text;
    check(tool.cook(inputs, recipe{{4}}, 2).error() == problem::invalid_input);
  }
  check(parent.status().current_revision == 1);
  inputs[1].json = R"({"friction":0.0,"restitution":1.0,"density":250.0})";
  install(2, asset::encoding::json);
  drain();
  auto current = m.find_resident(asset::ref<physics_material>{b}, 4);
  check(parent.status().current_revision == 2 && current && (*current)->density == 250 &&
        (*old)->density == 1000 && current->revision() == 2);
  app.request_stop();
  drain();
  check(app.phase() == application_phase::stopped && (*old)->density == 1000);
}
void builds() {
  auto generation = build_generation();
  auto type = generation->registry.resolve<scene_record>().stable_id();
  cooker tool{generation};
  std::vector<source_input> inputs{{caors::guid::v5(a, "source"),
                                    a,
                                    R"({"revision":7})",
                                    {{{b, 5},
                                      type,
                                      asset::requirement::required,
                                      asset::binding::pinned,
                                      asset::stage::before_decode},
                                     {{c, 5}, type}}},
                                   {caors::guid::v5(b, "source"), b, R"({"revision":9})"}};
  recipe settings{{5}};
  auto first = tool.cook(inputs, settings, 1);
  check(first && first->products.size() == 2);
  auto original = first->products.at({a, 5});
  std::reverse(inputs[0].dependencies.begin(), inputs[0].dependencies.end());
  std::reverse(inputs.begin(), inputs.end());
  auto second = tool.cook(inputs, settings, 1);
  check(second && second->products.at({a, 5}) == original &&
        second->descriptor.index_digest == first->descriptor.index_digest &&
        *caors::sha256(second->packed.view()) == *caors::sha256(first->packed.view()));
  auto invalid = inputs;
  invalid[0].source_id = invalid[1].source_id;
  check(tool.cook(invalid, settings, 2).error() == problem::duplicate);
  invalid = inputs;
  invalid[0].json = "{}";
  check(tool.cook(invalid, settings, 2).error() == problem::invalid_input);
  invalid = inputs;
  invalid[0].dependencies = {{{a, 5},
                              type,
                              asset::requirement::required,
                              asset::binding::live,
                              asset::stage::before_publish}};
  check(tool.cook(invalid, settings, 2).error() == problem::cycle);
  check(tool.cook(std::span{inputs}.last(1), settings, 2).error() == problem::missing_port);
  std::stop_source cancel;
  cancel.request_stop();
  check(tool.cook(inputs, settings, 2, cancel.get_token()).error() == problem::cancelled);
  auto corrupt = first->products;
  auto altered = *original;
  altered.digests.logical[0] ^= std::byte{1};
  corrupt[{a, 5}] = std::make_shared<const product>(altered);
  check(pack(corrupt, asset::encoding::messagepack, 1).error() == problem::invalid_output);
  check(tool.collect() == 0);
  {
    auto changed = inputs;
    changed[1].dependencies.pop_back();
    auto isolated = tool.cook(changed, settings, 2);
    check(isolated && isolated->products.at({a, 5})->fingerprint != original->fingerprint);
  }
  check(tool.collect() == 1);
  auto changed = settings;
  changed.target.id = 6;
  auto variant = tool.cook(std::span{inputs}.first(1), changed, 2);
  check(variant &&
        variant->products.at({b, 6})->fingerprint != first->products.at({b, 5})->fingerprint);
  changed.importer.require_geometry = true;
  check(!tool.cook(std::span{inputs}.first(1), changed, 2));
  settings.compiler.format = asset::encoding::json;
  auto json = tool.cook(inputs, settings, 2);
  check(json && json->products.at({a, 5})->fingerprint != original->fingerprint);
  application app;
  check(app.start() == start_result::ready);
  auto& w = *app.project()->create_world();
  auto& m = app.project()->assets();
  std::vector<vfs::memory_entry> files;
  for (auto& [k, item] : first->products)
    files.push_back({k.first.string() + "-5.gnla", item->loose});
  auto provider = vfs::memory(app.storage(), std::move(files));
  check(provider && app.project()->files().mount("res://", 0, *provider));
  check(bool(m.install_index(first->loose_index, *caors::sha256(first->loose_index.view()))));
  auto parent = *m.acquire(asset::ref<scene_record>{a}, 5);
  auto drain = [&] {
    for (int i = 0; i < 40; ++i)
      app.poll();
  };
  drain();
  check(parent.ready() && (*parent.try_snapshot())->revision == 7 &&
        m.find_resident(asset::ref<scene_record>{b}, 5));
  auto job = w.spawn(
      asset::package::open_async(io::file_handle::memory(app.storage().state(), json->packed),
                                 json->descriptor, json->packed_index));
  drain();
  check(job && job->ready());
  auto opened = std::move(*job).get();
  check(opened && m.install_package(*opened));
  drain();
  check(parent.status().current_revision == 2 && (*parent.try_snapshot())->revision == 7);
  settings.compiler.deflate = true;
  auto compressed = tool.cook(inputs, settings, 3);
#ifdef GNEISS_TEST_DEFLATE
  check(bool(compressed));
  auto plain = json->products.at({a, 5});
  auto coded = compressed->products.at({a, 5});
  check(coded->digests.logical == plain->digests.logical &&
        coded->digests.physical != plain->digests.physical &&
        coded->fingerprint != plain->fingerprint);
  asset::source target{
      type, 3, "res://item", coded->loose.view().size(), asset::encoding::json, 5, coded->digests};
  caors::memory_budget tiny{1}, enough{1u << 20};
  check(asset::read_loose(coded->loose, a, target, &tiny).error() == asset::error::budget &&
        tiny.used() == 0);
  {
    auto item = asset::read_loose(coded->loose, a, target, &enough);
    check(item && item->decoded && enough.used() >= item->payload.view().size());
  }
  check(enough.used() == 0);
  std::vector<std::byte> damaged(coded->loose.view().begin(), coded->loose.view().end());
  damaged.back() ^= std::byte{1};
  target.expected->physical = *caors::sha256(damaged);
  check(asset::read_loose(io::bytes::copy(damaged), a, target, &enough).error() ==
            asset::error::corrupt &&
        enough.used() == 0);
  auto next = w.spawn(
      asset::package::open_async(io::file_handle::memory(app.storage().state(), compressed->packed),
                                 compressed->descriptor, compressed->packed_index));
  drain();
  auto mounted = std::move(*next).get();
  check(mounted && m.install_package(*mounted));
  drain();
  check(parent.status().current_revision == 3 && (*parent.try_snapshot())->revision == 7);
  m.trim_chunks();
  check(m.chunk_bytes() == 0);
#else
  check(!compressed);
#endif
  app.request_stop();
  drain();
  check(app.phase() == application_phase::stopped);
}
}
int main() {
  mixed_bundle();
  sidecars();
  graphs();
  builds();
}
