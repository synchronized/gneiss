// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "document_store.h"
#include "identity.h"
#include "media_import.h"
#include "publish.h"
#include "writer.h"
#include <algorithm>
#include <caors/integration/math_type_declaration.h>
#include <caors/serialization/json.h>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <gneiss/application/application.h>
#include <gneiss/function/scene/mesh_renderer.h>
#include <gneiss/function/scene/scene_instance.h>
#include <gneiss/resource/audio/pcm.h>
#include <gneiss/resource/media/residency.h>
#include <gneiss/resource/scene/document.h>
#include <iostream>
#include <source_location>
#include <thread>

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
  auto path = base / "author.json";
  scene::author_document doc{};
  doc.contents.objects.push_back({{{}, a}, {}, 0, "初始", true, {}});
  check(stage_document(path, {}, doc) && !fs::exists(path) && !stage_document(path, {}, doc) &&
        recover_document(path));
  auto bytes = [&] {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  auto previous = bytes();
  doc.contents.objects.front().name = "修改";
  check(!stage_document(path, {}, doc) && stage_document(path, previous, doc));
  std::ofstream(path) << "external";
  check(!recover_document(path) && bytes() == "external");
  std::ofstream(path, std::ios::binary) << previous;
  check(recover_document(path) && bytes() != previous && !stage_document(path, previous, doc));
  check(stage_document(path, bytes(), doc));
  std::ofstream(base / "author.json.pending", std::ios::app) << "!";
  check(!recover_document(path));
  fs::remove(base / "author.json.pending");
  fs::remove(path);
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
std::string wav(unsigned length, unsigned channels, unsigned bits, unsigned rate = 48000) {
  std::string s = "RIFF";
  auto word = [&](unsigned n, unsigned width = 2) {
    for (unsigned i = 0; i < width; i++)
      s.push_back(static_cast<char>((n >> (i * 8)) & 255));
  };
  auto stride = channels * bits / 8;
  auto size = length * stride;
  word(36 + size + size % 2, 4);
  s += "WAVEfmt ";
  word(16, 4);
  word(1);
  word(channels);
  word(rate, 4);
  word(rate * stride, 4);
  word(stride);
  word(bits);
  s += "data";
  word(size, 4);
  for (unsigned i = 0; i < length; ++i)
    for (unsigned j = 0; j < channels; ++j)
      word((j ? 0x8000u : 0x1234u) << (bits - 16), bits / 8);
  if (size % 2)
    s.push_back(0);
  return s;
}
void audio_assets() {
  application app;
  check(app.start() == start_result::ready);
  auto& w = *app.project()->create_world();
  auto& m = app.project()->assets();
  cooker tool{app.project()->reflection()};
  std::vector<source_input> inputs{
      {caors::guid::v5(a, "wav"), a, wav(16385, 2, 24), {}, kind::audio}};
  // 末尾 320 帧的起点使用不同样本，区分 seek 前后的返回值。
  inputs[0].json[44 + 16065 * 6 + 2] = 0x20;
  auto broken = inputs;
  auto oversized = wav(1, 1, 16);
  oversized[40] = 4; // data 声明超过剩余字节数。
  auto truncated = wav(1, 1, 24);
  truncated.pop_back();
  auto unsupported = wav(1, 1, 16);
  unsupported[20] = 3; // IEEE 浮点格式。
  for (auto& data : {wav(0, 1, 16), wav(3, 3, 16), oversized, truncated, unsupported}) {
    broken[0].json = data;
    check(tool.cook(broken, recipe{{4}}, 1).error() == problem::invalid_input);
  }
  auto drain = [&] {
    for (int i = 0; i < 50; ++i)
      app.poll();
  };
  auto mount = [&](std::uint64_t revision) {
    recipe settings{{4}};
    if (revision == 2)
      settings.compiler.format = asset::encoding::json;
#ifdef GNEISS_TEST_DEFLATE
    settings.compiler.deflate = true;
#endif
    auto built = tool.cook(inputs, settings, revision);
    check(bool(built));
    auto job = w.spawn(
        asset::package::open_async(io::file_handle::memory(app.storage().state(), built->packed),
                                   built->descriptor, built->packed_index));
    drain();
    check(job && job->ready());
    auto package = std::move(*job).get();
    check(package && m.install_package(*package));
    drain();
  };
  mount(1);
  auto sound = *m.acquire(asset::ref<audio_clip>{a}, 4);
  drain();
  check(sound.ready() && !m.chunk_bytes());
  auto old = *sound.try_snapshot();
  check(old->frames == 16385 && old->rate == 48000 && old->channels == 2 && old.chunk_count() == 2);
  auto read = [&](auto clip, unsigned first, unsigned limit) {
    auto task = w.spawn(asset::read_pcm(m, clip, first, limit));
    drain();
    check(task && task->ready());
    return std::move(*task).get();
  };
  check(read(old, 0, 0).error() == asset::error::bounds &&
        read(old, 16385, 1).error() == asset::error::bounds);
  {
    auto last = read(old, 16383, 10);
    check(last && last->view().size() == 4 && last->view()[0] == std::byte{0x34} &&
          last->view()[1] == std::byte{0x12} && last->view()[3] == std::byte{0x80});
    auto again = read(old, 16383, 1);
    check(again && again->view().data() == last->view().data());
  }
  m.trim_chunks();
  check(!m.chunk_bytes());
  inputs[0].json = wav(1, 1, 16);
  auto ramp = wav(2, 1, 16, 24000);
  ramp[44] = ramp[45] = ramp[46] = 0;
  ramp[47] = 0x40;
  inputs.push_back({caors::guid::v5(b, "wav"), b, ramp, {}, kind::audio});
  auto high_id = caors::guid::v5(c, "96k");
  inputs.push_back(
      {caors::guid::v5(high_id, "wav"), high_id, wav(7, 1, 16, 96000), {}, kind::audio});
  inputs.push_back({caors::guid::v5(c, "cd"), c, wav(441, 1, 16, 44100), {}, kind::audio});
  mount(2);
  check(sound.ready() && sound.status().current_revision == 2);
  auto tail = read(old, 16384, 100);
  auto mono = read(*sound.try_snapshot(), 0, 100);
  check(tail && tail->view().size() == 4 && mono && mono->view().size() == 2 &&
        mono->view()[1] == std::byte{0x12});
#if GNEISS_HAS_OFFLINE_AUDIO
  auto* audio = app.audio(48000);
  check(audio && !app.audio(44100));
  auto& local = *app.project()->create_world();
  auto cd = *m.acquire(asset::ref<audio_clip>{c}, 4);
  drain();
  check(cd.ready());
  {
    application other;
    check(other.start() == start_result::ready);
    auto* foreign = other.project()->create_world();
    check(foreign && !audio->play(*cd.try_snapshot(), foreign) && !audio->listener(*foreign, {}));
    other.request_stop();
    other.poll();
  }
  auto converted = audio->play(*cd.try_snapshot());
  drain();
  std::array<float, 320> portion{};
  for (unsigned i = 1; i <= 3; ++i) {
    check(audio->mix(portion));
    auto status = audio->status(converted);
    check(status && status->cursor == 147 * i && status->ended == (i == 3) && status->missing == 0);
  }
  auto low = *m.acquire(asset::ref<audio_clip>{b}, 4);
  drain();
  check(low.ready());
  auto slow = audio->play(*low.try_snapshot());
  drain();
  std::array<float, 8> block{};
  check(audio->mix(block) && block[0] == 0 && block[2] == 0.25f && block[4] == 0.5f &&
        block[6] == 0.5f);
  check(audio->status(slow)->ended && audio->status(slow)->cursor == 2 &&
        !audio->status(slow)->missing);
  auto high = *m.acquire(asset::ref<audio_clip>{high_id}, 4);
  drain();
  check(high.ready());
  auto down = audio->play(*high.try_snapshot());
  drain();
  check(audio->mix(block) && block[6] > 0 && audio->status(down)->cursor == 7 &&
        audio->status(down)->ended && !audio->status(down)->missing);
  auto mono_loop = audio->play(*sound.try_snapshot(), &local, true);
  using bus = audio_bus;
  check(audio->route(mono_loop, bus::music) && audio->connect(bus::music, bus::ui));
  check(!audio->connect(bus::ui, bus::music) && !audio->connect(bus::master, bus::sfx));
  check(audio->bus_volume(bus::music, 0, 4) && audio->bus_volume(bus::ui, 0.5f));
  drain();
  constexpr float level = 0x1234 / 32768.f;
  check(audio->mix(block) && block[0] == level * 0.375f && block[2] == level * 0.25f &&
        block[6] == 0);
  check(audio->bus_volume(bus::music, 1) && audio->mute(bus::ui, true) && audio->mix(block) &&
        block[0] == 0);
  check(audio->mute(bus::ui, false) && audio->mix(block) && block[0] == level * 0.5f);
  for (int i = 0; i < 32; ++i)
    check(audio->mute(bus::master, false));
  check(!audio->connect(bus::music, bus::master) && !audio->mute(bus::master, true));
  check(audio->mix(block) && block[0] == level * 0.5f && !audio->connect(bus::ui, bus::music));
  check(audio->route(mono_loop, bus::sfx));
  emitter_pose emitter;
  emitter.transform.position = {1, 0, 0};
  check(!audio->emitter(mono_loop, emitter));
  check(audio->listener(local, {}) && audio->emitter(mono_loop, emitter) && audio->mix(block));
  check(block[1] > block[0] && block[1] > 0);
  auto near = block[1];
  emitter.transform.position = {4, 0, 0};
  check(audio->emitter(mono_loop, emitter) && audio->mix(block) && block[1] < near && block[1] > 0);
  emitter.inner = 0.2f;
  emitter.outer = 0.5f;
  emitter.outer_gain = 0;
  emitter.transform.forward = {1, 0, 0};
  check(audio->emitter(mono_loop, emitter) && audio->mix(block) && block[0] == 0 && block[1] == 0);
  emitter.transform.forward = {-1, 0, 0};
  check(audio->emitter(mono_loop, emitter) && audio->mix(block) && block[1] > 0);
  audio_pose turned;
  turned.forward = {0, 0, 1};
  check(audio->listener(w, turned) && audio->mix(block) && block[1] > block[0]);
  check(audio->listener(local, turned) && audio->mix(block) && block[0] > block[1]);
  turned.up = turned.forward;
  check(!audio->listener(local, turned) && audio->stop(mono_loop));
  auto fast = audio->play(old, &local);
  check(!audio->pitch(fast, 0) && audio->pitch(fast, 2));
  drain();
  check(audio->mix(block) && audio->status(fast)->cursor == 8);
  check(audio->pitch(fast, 1));
  emitter.transform.velocity = {-70, 0, 0};
  check(audio->emitter(fast, emitter));
  std::array<float, 200> shifted{};
  check(audio->mix(shifted) && audio->status(fast)->cursor > 108);
  check(audio->stop(fast));
  auto left = audio->play(old, &local);
  auto right = audio->play(old);
  check(left && right && audio->pause(right, true));
  app.poll();
  check(audio->seek(left, 16065));
  // 首块只剩 319 帧，下一块的最后一帧一并预填。
  drain();
  check(audio->status(left)->buffered == 320);
  std::array<float, 1024> output{};
  check(audio->mix(output) && output[0] == 0x2034 / 32768.f && output[1] == -1.f);
  check(audio->status(left)->ended && audio->status(left)->missing == 0 &&
        audio->status(right)->cursor == 0);
  check(std::all_of(output.begin() + 640, output.end(), [](float x) { return x == 0; }));
  auto next = audio->play(old, &local);
  check(next && next.slot == left.slot && !audio->stop(left));
  check(audio->pause(right, false) && audio->volume(next, 0.5f) && audio->volume(right, 0.5f));
  drain();
  check(audio->status(next)->buffered == 1024 && audio->status(right)->buffered == 1024);
  check(audio->mix(output) && output[0] == 0x1234 / 32768.f && output[1] == -1.f);
  check(audio->mix(std::span{output}.first(384)) && audio->status(next)->buffered == 320);
  check(audio->mix(output) && audio->status(next)->cursor == 1024 &&
        audio->status(next)->missing == 192);
  check(std::all_of(output.begin() + 640, output.end(), [](float x) { return x == 0; }));
  drain();
  check(audio->status(next)->buffered == 1024);
  local.request_stop();
  drain();
  check(!audio->status(next) && !audio->play(old, &local) && audio->status(right)->cursor == 1024);
  // 消费部分环后续填，下一次混音跨越物理末尾。
  check(audio->mix(std::span{output}.first(2)) && audio->status(right)->cursor == 1025);
  drain();
  std::array<float, 2048> wrap{};
  check(audio->mix(wrap) && wrap.front() == 0x1234 / 65536.f && wrap.back() == -0.5f);
  check(audio->status(right)->cursor == 2049 && audio->status(right)->missing == 192);
  app.poll();
  check(audio->stop(right) && !audio->stop(right));
  auto loop = audio->play(*sound.try_snapshot(), nullptr, true);
  drain();
  check(loop && audio->mix(output) && output[0] == output[1] && output[1023] == 0x1234 / 32768.f);
  check(!audio->status(loop)->missing && audio->status(loop)->cursor == 0);
  check(audio->stop(loop));
  // 命令满时普通操作被拒绝，停止不依赖剩余命令容量。
  auto full = audio->play(old);
  drain();
  for (unsigned i = 0; i < 16; ++i)
    check(audio->volume(full, 0.25f));
  check(!audio->pause(full, true) && !audio->status(full)->paused && audio->stop(full));
#if GNEISS_HAS_AUDIO_DEVICE
  auto timed = [&](auto ready) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (!ready() && std::chrono::steady_clock::now() < deadline) {
      app.poll();
      std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    check(ready());
  };
  auto background = audio->play(old, nullptr, true);
  check(audio->route(background, bus::voice) && audio->bus_volume(bus::voice, 0.3f, 512));
  auto once = audio->play(*sound.try_snapshot());
  drain();
  check(audio->start_device(true) && !audio->mix(output) && !audio->start_device(true));
  timed([&] { return audio->status(once)->ended && audio->status(background)->cursor > 0; });
  auto endpoint = audio->play(old);
  check(endpoint && audio->seek(endpoint, 16065));
  timed([&] { return audio->status(endpoint)->ended; });
  check(audio->status(endpoint)->cursor == 16385);
  for (unsigned i = 0; i < 64; ++i) {
    auto id = audio->play(old);
    check(id && audio->seek(id, i) && audio->pause(id, true) && audio->stop(id));
    app.poll();
    if (i % 8 == 7) {
      audio->stop_device();
      check(audio->start_device(true));
    }
  }
  check(audio->stop(background));
  audio->stop_device();
  check(audio->mix(output) &&
        std::all_of(output.begin(), output.end(), [](float v) { return v == 0; }));
#endif
  for (int i = 0; i < 16; ++i)
    check(bool(audio->play(old)));
  check(!audio->play(old));
  app.poll();
#endif
  m.close();
#if GNEISS_HAS_OFFLINE_AUDIO
  auto rejected = audio->play(old);
  check(!rejected);
  drain();
  auto failed = audio->play(old);
  drain();
  check(failed && audio->status(failed)->failure == asset::error::closed);
#if GNEISS_HAS_AUDIO_DEVICE
  check(audio->start_device(true));
#endif
#endif
  check(read(old, 0, 1).error() == asset::error::closed);
  app.request_stop();
  drain();
  check(app.phase() == application_phase::stopped && tail->view()[0] == std::byte{0x34});
}
void scene_packages(bool fixtures = false) {
  auto generation = build_generation();
  check(bool(generation));
  auto plan = generation->plan<caors::transform>();
  check(bool(plan));
  caors::transform pose;
  pose.translation.x = 5.f;
  auto value = plan->capture(caors::meta::make_any_ref(plan->root_type(), pose));
  check(bool(value));
  scene::prefab_library library;
  scene::object_record obj{{{}, a}, {},   0,
                           "unit",  true, {{b, plan->root_type().stable_id(), *value}}};
  library[a].contents.objects.push_back(obj);
  asset::ref<scene::prefab_asset> ref{a};
  scene::object_graph doc;
  doc.prefab_instances.push_back({c, ref, {}});
  if (!fixtures) {
    // 通过同一份模板生成带额外子节点的关卡，验证打包后仍能按实例地址定位。
    doc.overrides.push_back(
        {c, {{}, a}, scene::add_prefab_instance{ref, {scene::object_address{{c}, b}}}, {b}});
    doc.prefab_instances.front().overrides = {
        {a, {{}, b}, scene::add_object{"子节点", true, {scene::object_address{{}, a}}}},
        {b, {{}, b}, scene::add_component{obj.components.front()}, {a}}};
  }
  auto hierarchy = library;
  auto variant = caors::guid::v5(a, "variant");
  hierarchy[variant].base = ref;
  hierarchy[b].contents.objects.push_back(obj);
  hierarchy[b].contents.prefab_instances.push_back(
      {c, asset::ref<scene::prefab_asset>{variant}, {obj.address}});
  hierarchy[c].contents.objects.push_back(obj);
  std::set<caors::guid> visited{c};
  auto nested =
      scene::resolve_prefab(asset::ref<scene::prefab_asset>{b}, hierarchy, nullptr, &visited);
  check(nested && visited == std::set<caors::guid>{a, b, variant});
  auto level = scene_source(caors::guid::v5(b, "graph"), b, doc, library);
  auto unit = prefab_source(caors::guid::v5(a, "unit"), ref, library);
  check(level && unit && level->dependencies.empty());
  if (fixtures) {
    check(bool(std::ofstream("level.json", std::ios::binary) << level->json));
    check(bool(std::ofstream("unit.json", std::ios::binary) << unit->json));
    return;
  }
  cooker tool{generation};
  std::vector<source_input> inputs{*level, *unit};
  for (auto format : {asset::encoding::json, asset::encoding::messagepack}) {
    recipe settings{{4}, {}, {format}};
    auto built = tool.cook(inputs, settings, 1);
    check(built && built->products.size() == 2);
    auto wrong = inputs.front();
    wrong.json = "{}";
    check(!tool.cook(std::span{&wrong, 1}, settings, 2));
    auto alone = tool.cook(std::span{&inputs.front(), 1}, settings, 2);
    check(alone && alone->products.begin()->second == built->products.at({b, 4}));
    auto tracked = inputs.front();
    tracked.composition.emplace(a, digest("base-v1"));
    auto previous_build = tool.cook(std::span{&tracked, 1}, settings, 3);
    tracked.composition.at(a) = digest("base-v2");
    auto changed = tool.cook(std::span{&tracked, 1}, settings, 4);
    check(previous_build && changed &&
          previous_build->products.at({b, 4}) != changed->products.at({b, 4}));
    application app;
    check(app.start() == start_result::ready);
    auto& host = *app.project();
    auto& world = *host.create_world();
    auto drain = [&] {
      for (int i = 0; i < 32; ++i)
        app.poll();
    };
    auto opening = world.spawn(
        asset::package::open_async(io::file_handle::memory(app.storage().state(), built->packed),
                                   built->descriptor, built->packed_index));
    drain();
    check(opening && opening->ready());
    auto package = std::move(*opening).get();
    check(package && host.assets().install_package(*package));
    auto first =
        scene::prepared::instantiate_async(host, world, asset::ref<scene::scene_asset>{b}, 4);
    auto second = scene::prepared::instantiate_async(host, world, ref, 4);
    auto& other = *host.create_world();
    auto shared =
        scene::prepared::instantiate_async(host, other, asset::ref<scene::scene_asset>{b}, 4);
    drain();
    check(shared && shared->ready());
    auto z = std::move(*shared).get();
    check(first && second && first->ready() && second->ready());
    auto x = std::move(*first).get(), y = std::move(*second).get();
    check(x && y && app.tick(std::chrono::milliseconds{0}));
    auto& data = world.entities();
    auto entity = x->find(data, scene::object_address{{c}, a});
    check(entity && data.matrix(entity) && (*data.matrix(entity))[3].x == 5.f);
    auto added = x->find(data, scene::object_address{{c}, b});
    check(added && data.parent(added) == entity && data.matrix(added) &&
          (*data.matrix(added))[3].x == 10.f && !y->find(data, scene::object_address{{}, b}));
    auto instance = x->find(data, scene::object_address{{a}, a});
    check(instance && data.parent(instance) == added && data.matrix(instance) &&
          (*data.matrix(instance))[3].x == 15.f);
    check(y->find(data, scene::object_address{{}, a}) && x->unload(data) && y->unload(data));
    check(z && z->id() && z->id() != x->id());
    world.request_stop();
    drain();
    auto& live = other.entities();
    auto remaining = z->find(live, scene::object_address{{c}, a});
    check(remaining && live.matrix(remaining) && (*live.matrix(remaining))[3].x == 5.f);
    app.request_stop();
    drain();
  }
}
void mesh_prefab() {
  auto generation = build_generation();
  check(bool(generation));
  auto plan = generation->plan<mesh_renderer_description>();
  check(bool(plan));
  auto extra = caors::guid::v5(c, "extra");
  mesh_renderer_description d{
      asset::ref<mesh>{b}, asset::ref<material>{c}, {asset::ref<material>{extra}}};
  auto data = plan->capture(caors::meta::make_any_ref(plan->root_type(), d));
  check(bool(data));
  scene::prefab_library library;
  library[a].contents.objects.push_back(
      {{{}, a}, {}, 0, "unit", true, {{b, mesh_renderer_description::component_type, *data}}});
  asset::ref<scene::prefab_asset> ref{a};
  auto hits = scene::scan_references(library[a].contents.objects, *generation);
  check(hits && hits->components.size() == 3);
  for (auto expected : {b, c, extra})
    check(std::ranges::any_of(hits->components, [&](const auto& hit) {
      return hit.from.component_id == b && hit.occurrence.id == expected;
    }));
  auto unit = prefab_source(caors::guid::v5(a, "unit"), ref, library);
  check(bool(unit));
  source_input inputs[] = {
      *unit,
      {caors::guid::v5(b, "mesh"), b, "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", {}, kind::geometry}};
  cooker tool{generation};
  auto built = tool.cook(inputs, recipe{{4}, {}, {asset::encoding::messagepack}}, 1);
  check(bool(built));
  application app;
  check(app.start() == start_result::ready);
  auto& host = *app.project();
  auto& world = *host.create_world();
  auto drain = [&] {
    for (int i = 0; i < 64; ++i)
      app.poll();
  };
  auto opening = world.spawn(
      asset::package::open_async(io::file_handle::memory(app.storage().state(), built->packed),
                                 built->descriptor, built->packed_index));
  drain();
  check(opening && opening->ready());
  auto package = std::move(*opening).get();
  check(package && host.assets().install_package(*package));
  // 准备阶段只要求登记正确类型的资产，材质内容可以稍后就绪。
  auto type = generation->registry.resolve<material>().stable_id();
  check(bool(host.assets().set_source(c, {type, 1, "res://first", 128, asset::encoding::json, 4})));
  auto missing = scene::prepared::instantiate_async(host, world, ref, 4);
  drain();
  check(missing && missing->ready() && !std::move(*missing).get());
  check(bool(
      host.assets().set_source(extra, {type, 1, "res://second", 128, asset::encoding::json, 4})));
  auto spawning = scene::prepared::instantiate_async(host, world, ref, 4);
  drain();
  check(spawning && spawning->ready());
  auto live = std::move(*spawning).get();
  check(live && app.tick(std::chrono::milliseconds{0}));
  auto& entities = world.entities();
  auto id = live->find(entities, scene::object_address{{}, a});
  check(id && entities.inspect<mesh_renderer>(id, [&](const auto& component) {
    auto saved = ecs::component_traits<mesh_renderer>::capture(component);
    check(saved.geometry.id() == b && saved.surface.id() == c &&
          saved.additional_surfaces.size() == 1 && saved.additional_surfaces.front().id() == extra);
  }));
  const scene::component_address renderer{{{}, a}, b};
  auto attached = live->find(entities, renderer);
  check(attached && attached == entities.version<mesh_renderer>(id));
  check(live->unload(entities));
  auto stale = mesh_renderer::apply(entities, host.assets(), *attached, 0, {});
  check(!stale && stale.error() == asset::error::stale && !live->find(entities, renderer));
  app.request_stop();
  drain();
}
void nested_scene_package() {
  using namespace scene;
  using ref = asset::ref<prefab_asset>;
  auto generation = build_generation();
  check(static_cast<bool>(generation));
  auto plan = generation->plan<caors::transform>();
  check(static_cast<bool>(plan));
  caors::transform pose;
  pose.translation.x = 3.F;
  auto value = plan->capture(caors::meta::make_any_ref(plan->root_type(), pose));
  check(static_cast<bool>(value));
  const auto type = plan->root_type().stable_id();
  auto id = [](const char* name) { return caors::guid::v5(a, name); };
  const auto m = id("M"), n = id("N"), r = id("R"), k = id("component");
  const auto x = id("X"), y = id("Y"), z = id("Z"), w = id("W");
  const auto local = id("local"), sibling = id("sibling"), outer = id("outer");
  const auto level = id("scene");
  object_graph light, gate, variant, doc;
  light.objects = {{{{}, m}, {}, 0, "M", true, {{k, type, *value}}},
                   {{{}, n}, object_address{{}, m}, 0, "N", true, {}}};
  light.overrides.push_back({id("link"), {{}, m}, bind_reference{local, {{{}, n}, {}}}});
  gate.objects.push_back({{{}, r}, {}, 0, "R", true, {}});
  for (auto lamp : {z, w})
    gate.prefab_instances.push_back({lamp, ref{a}, {object_address{{}, r}, 0}});
  gate.overrides.push_back(
      {id("peer"), {{w}, m}, bind_reference{sibling, {{{z}, m}, k}, reference_origin::document}});
  variant.overrides.push_back(
      {id("move"),
       {{z}, m},
       property_override{k,
                         {caors::property_step{"translation"}, caors::property_step{"x"}},
                         caors::value{5.F},
                         type}});
  doc.objects.push_back({{{}, c}, {}, 0, "C", true, {}});
  for (auto door : {x, y})
    doc.prefab_instances.push_back({door, ref{id("variant")}, {}});
  doc.overrides.push_back({id("scene-link"),
                           {{x, z}, m},
                           bind_reference{outer, {{{}, c}, {}}, reference_origin::document}});

  author_documents docs;
  auto capture = [&](guid key, object_graph graph_data, ref base = {}) {
    auto saved = capture_document(key == level ? document_kind::scene : document_kind::prefab,
                                  std::move(graph_data), *generation, base);
    check(static_cast<bool>(saved));
    docs.emplace(key, std::move(*saved));
  };
  capture(a, light);
  capture(b, gate);
  capture(id("variant"), variant, ref{b});
  auto library = migrate_library(docs, *generation);
  check(static_cast<bool>(library));
  capture(level, doc);
  auto preview = resolve_overrides(docs, level);
  check(preview && !preview->has_conflicts() && preview->objects().size() == 11);
  auto expected = encode(scene_asset{preview->objects()});
  if (!expected) {
    check(false);
    return;
  }
  auto json = caors::serialization::json::encode(*expected);
  auto input = scene_source(id("source"), level, doc, *library);
  check(input && input->dependencies.empty() && json &&
        input->json == std::string_view(json->data(), json->size()));
  // 只打包展开后的场景，运行时没有来源模板可供回查。
  cooker tool{generation};
  auto built = tool.cook(std::span{&*input, 1}, recipe{{4}, {}, {asset::encoding::messagepack}}, 1);
  check(built && built->products.size() == 1);
  application app;
  check(app.start() == start_result::ready);
  auto& host = *app.project();
  auto& world = *host.create_world();
  auto& data = world.entities();
  auto drain = [&] {
    for (int i = 0; i < 32; ++i)
      app.poll();
  };
  auto opening = world.spawn(
      asset::package::open_async(io::file_handle::memory(app.storage().state(), built->packed),
                                 built->descriptor, built->packed_index));
  drain();
  check(opening && opening->ready());
  auto package = std::move(*opening).get();
  check(package && host.assets().install_package(*package));
  auto load = [&] {
    return prepared::instantiate_async(host, world, asset::ref<scene_asset>{level}, 4);
  };
  auto first = load();
  auto second = load();
  drain();
  check(first && second && first->ready() && second->ready());
  auto one = std::move(*first).get();
  auto two = std::move(*second).get();
  check(one && two);
  check(app.tick(std::chrono::milliseconds{0}));
  check(one->id() && two->id() && one->id() != two->id());
  std::vector<ecs::entity_id> seen;
  for (auto* live : {&*one, &*two}) {
    for (const auto& obj : preview->objects()) {
      auto entity = live->find(data, obj.address);
      check(static_cast<bool>(entity));
      check(std::ranges::find(seen, entity) == seen.end());
      seen.push_back(entity);
    }
    for (auto door : {x, y}) {
      for (auto lamp : {z, w}) {
        object_address address{{door, lamp}, m};
        auto entity = live->find(data, address);
        auto target = live->bound(data, address, local);
        check(target && target->entity == live->find(data, object_address{{door, lamp}, n}));
        check(live->find(data, component_address{address, k}).has_value());
        auto matrix = data.matrix(entity);
        check(matrix && (*matrix)[3].x == (lamp == z ? 5.F : 3.F));
      }
      auto peer = live->bound(data, {{door, w}, m}, sibling);
      check(peer && peer->entity == live->find(data, object_address{{door, z}, m}));
    }
    auto link = live->bound(data, {{x, z}, m}, outer);
    check(link && link->entity == live->find(data, object_address{{}, c}) &&
          !live->bound(data, {{y, z}, m}, outer));
  }
  check(seen.size() == 22);
  check(one->unload(data));
  for (std::size_t i = 0; i < 11; ++i)
    check(!data.alive(seen[i]) && two->find(data, preview->objects()[i].address) == seen[i + 11] &&
          data.alive(seen[i + 11]));
  check(two->unload(data));
  app.request_stop();
  drain();
}
void shader_packages() {
  auto generation = build_generation();
  auto type = generation->registry.resolve<shader_archive>().stable_id();
  source_input inputs[] = {{caors::guid::v5(a, "source"), a, "A", {}, kind::shader},
                           {caors::guid::v5(b, "source"), b, "B", {}, kind::shader}};
  check(!cooker{generation}.cook(inputs, {}, 1));
  // 编译器替身仅检查通用管线的缓存和事务，真实 GRSL 由绘制测试覆盖。
  int calls = 0;
  caors::sha256_digest revision{};
  cooker tool{generation,
              [&](const source_input& in, const shader_requests&) -> outcome<shader_plan> {
                return shader_plan{in.asset_id == a ? revision : caors::sha256_digest{},
                                   [&]() -> outcome<io::bytes> {
                                     ++calls;
                                     if (in.json == "bad")
                                       return caors::unexpected{problem::invalid_input};
                                     return io::bytes::copy(std::as_bytes(std::span{in.json}));
                                   }};
              }};
  auto first = tool.cook(inputs, {}, 1);
  check(first && calls == 2);
  auto again = tool.cook(inputs, {}, 2);
  check(again && again->products == first->products && calls == 2);
  inputs[0].json = "new";
  inputs[1].json = "bad";
  check(!tool.cook(inputs, {}, 3) && calls == 4);
  inputs[1].json = "B";
  auto next = tool.cook(inputs, {}, 3);
  check(next && calls == 5 && next->products.at({b, 0}) == first->products.at({b, 0}) &&
        next->products.at({a, 0}) != first->products.at({a, 0}));
  revision[0] = std::byte{1};
  auto changed = tool.cook(inputs, {}, 4);
  check(changed && calls == 6 && changed->products.at({a, 0}) != next->products.at({a, 0}) &&
        changed->products.at({b, 0}) == next->products.at({b, 0}));
  // 固定依赖传播上游编译计划的变化。
  inputs[1].dependencies.push_back({{a, 0},
                                    type,
                                    asset::requirement::required,
                                    asset::binding::pinned,
                                    asset::stage::before_publish});
  auto pinned = tool.cook(inputs, {}, 5);
  check(pinned && calls == 7);
  revision[0] = std::byte{2};
  auto propagated = tool.cook(inputs, {}, 6);
  check(propagated && calls == 9 && propagated->products.at({b, 0}) != pinned->products.at({b, 0}));
  auto set = split_packages(*next, 1);
  check(set && set->files.size() == 2);
  auto& item = *next->products.at({a, 0});
  auto bytes = item.loose.view();
  asset::source target{
      type, 3, "res://shader", bytes.size(), asset::encoding::messagepack, 0, item.digests};
  auto length = asset::prefix_size(bytes, bytes.size());
  check(bool(length));
  auto header = asset::read_prefix(bytes.first(*length), a, target);
  check(header && header->parts.size() == 1);
  auto ops = generation->loaders.find(type)->ops;
  shader_archive shape{3};
  check(ops.layout()(&shape, header->parts));
  ++shape.bytes;
  check(!ops.layout()(&shape, header->parts));
  --shape.bytes;
  header->parts.front().usage = asset::semantic::rgba8;
  check(!ops.layout()(&shape, header->parts));
}
void uv_seams() {
  const std::string header = "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 1\nvt 1 0\nvt 0 0\n";
  auto split = import_obj(header + "g lod0\nf 1/1 2/2 3/3\ng lod1\nf 1/2 2/2 3/3\n");
  check(split && split->descriptor.vertices == 4 && split->chunks.size() == 3);
  auto data = split->chunks[0].bytes.view();
  check(data.size() == 80 && split->chunks[0].usage == asset::semantic::positions_uv0);
  // 两个角位置相同，V 翻转后分别是 0、1，较粗一级的索引指向拆分后的顶点。
  check(std::equal(data.begin(), data.begin() + 12, data.begin() + 60) &&
        data[19] == std::byte{0} && data[79] == std::byte{0x3f} &&
        split->chunks[2].bytes.view()[0] == std::byte{3});
  const auto normals = header + "vn 0 0 2\nvn 0 0 -1\n";
  auto hard = import_obj(normals + "f 1/1/1 2/2/1 3/3/1\nf 1/1/2 3/3/1 2/2/1");
  check(hard && hard->descriptor.vertices == 4 &&
        hard->chunks[0].usage == asset::semantic::positions_uv0_normal);
  auto bytes = hard->chunks[0].bytes.view();
  check(bytes.size() == 128 && bytes[31] == std::byte{0x3f} && bytes[127] == std::byte{0xbf} &&
        hard->chunks[1].bytes.view()[12] == std::byte{3});
  for (auto face : {"f 1/1/3 2/2/1 3/3/1", "f 1/1/1 2/2 3/3", "vn 0 0 0\nf 1/1/3 2/2/1 3/3/1"})
    check(!import_obj(normals + face));
  for (auto face : {"f 1/1 2/2 3", "f 1/0 2/2 3/3", "f 1/4 2/2 3/3", "f 1/1/1 2/2 3/3",
                    "f 1/1 2/2 4/3", "f 1/1 2/2 3/3\nf 1 2 3"})
    check(!import_obj(header + face));
}
void png_import() {
  // 2×1，左侧不透明品红，右侧透明黑。
  constexpr unsigned char image[] = {
      137, 80,  78,  71,  13,  10, 26,  10,  0,   0,   0,   13, 73,  72,  68, 82, 0,   0,  0,
      2,   0,   0,   0,   1,   8,  6,   0,   0,   0,   244, 34, 127, 138, 0,  0,  0,   16, 73,
      68,  65,  84,  120, 156, 99, 248, 207, 240, 255, 63,  3,  16,  0,   0,  18, 246, 2,  254,
      40,  114, 174, 240, 0,   0,  0,   0,   73,  69,  78,  68, 174, 66,  96, 130};
  std::string data(reinterpret_cast<const char*>(image), sizeof(image));
  auto result = import_texture(data);
  check(result && result->descriptor.width == 2 && result->descriptor.height == 1 &&
        result->descriptor.levels == 2 && result->chunks.size() == 2);
  auto base = result->chunks[0].bytes.view();
  auto mip = result->chunks[1].bytes.view();
  check(base.size() == 8 && base[0] == std::byte{255} && base[3] == std::byte{255} &&
        base[7] == std::byte{0});
  check(mip.size() == 4 && mip[0] == std::byte{128} && mip[1] == std::byte{0} &&
        mip[2] == std::byte{128} && mip[3] == std::byte{128});
  check(!import_texture(data.substr(0, data.size() - 1)) && !import_texture(data + "!"));
  data[29] ^= 1;
  check(!import_texture(data));
}
void streaming() {
  png_import();
  uv_seams();
  application app;
  check(app.start() == start_result::ready);
  auto& w = *app.project()->create_world();
  auto& m = app.project()->assets();
  auto generation = app.project()->reflection();
  cooker tool{generation};
  std::vector<source_input> inputs{
      {caors::guid::v5(a, "mesh"), a, "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", {}, kind::geometry},
      {caors::guid::v5(b, "texture"), b, "P6\n3 1\n255\nAAABBBCCC", {}, kind::image}};
  auto drain = [&] {
    for (int i = 0; i < 60; ++i)
      app.poll();
  };
  auto mount = [&](const bundle& built, io::bytes file) {
    auto job =
        w.spawn(asset::package::open_async(io::file_handle::memory(app.storage().state(), file),
                                           built.descriptor, built.packed_index));
    drain();
    check(job && job->ready());
    auto value = std::move(*job).get();
    check(value && m.install_package(*value));
  };
  auto read = [&](const auto& snap, std::uint32_t id) {
    auto job = w.spawn(m.read_chunk_async(snap, id));
    drain();
    check(job && job->ready());
    return std::move(*job).get();
  };
  auto encoded = caors::serialization::json::encode(*generation->plan<scene_record>(),
                                                    scene_record{42, asset::ref<mesh>{a}});
  check(bool(encoded));
  inputs.push_back({caors::guid::v5(c, "scene"),
                    c,
                    std::string{*encoded},
                    {{{a, 4},
                      generation->registry.resolve<mesh>().stable_id(),
                      asset::requirement::required,
                      asset::binding::pinned,
                      asset::stage::before_publish}}});
  auto invalid = inputs;
  invalid[0].json += "f 1 2 4\n";
  check(!tool.cook(invalid, recipe{{4}}, 1));
  invalid = inputs;
  invalid[1].json.pop_back();
  check(!tool.cook(invalid, recipe{{4}}, 1));
  auto first = tool.cook(inputs, recipe{{4}}, 1);
  check(bool(first));
  auto& item = *first->products.at({a, 4});
  auto bytes = item.loose.view();
  asset::source target{item.type,   1, "res://mesh", bytes.size(), asset::encoding::messagepack, 4,
                       item.digests};
  auto length = asset::prefix_size(bytes, bytes.size());
  check(length && *length + 48 == bytes.size());
  auto prefix = bytes.first(*length);
  auto header = asset::read_prefix(prefix, a, target);
  check(header && header->parts.size() == 2);
  std::vector<std::byte> bad(prefix.begin(), prefix.end());
  bad[112] ^= std::byte{1};
  check(!asset::read_prefix(bad, a, target));
  bad[112] ^= std::byte{1};
  bad[bad.size() - 72 + 16] ^= std::byte{1};
  check(!asset::read_prefix(bad, a, target));
  auto ops = generation->loaders.find(item.type)->ops;
  mesh shape{3, 3};
  auto& parts = header->parts;
  check(ops.layout()(&shape, parts));
  auto indices = bytes.last(12);
  std::vector<std::byte> out(indices.begin(), indices.end());
  out[0] = std::byte{3};
  parts[1].digest = *caors::sha256(out);
  check(!asset::decode_part(io::bytes::copy(out), parts[1], nullptr));
  parts[0].decoded = 24;
  check(!ops.layout()(&shape, parts));
  mount(*first, first->packed);
  application loose;
  check(loose.start() == start_result::ready);
  auto& other = loose.project()->assets();
  auto provider = vfs::memory(loose.storage(), {{a.string() + "-4.gnla", item.loose}});
  check(provider && loose.project()->files().mount("res://", 0, *provider));
  check(bool(other.install_index(first->loose_index, *caors::sha256(first->loose_index.view()))));
  auto handle = *other.acquire(asset::ref<mesh>{a}, 4);
  auto& world2 = *loose.project()->create_world();
  auto pump = [&] {
    for (int i = 0; i < 60; ++i)
      loose.poll();
  };
  pump();
  check(handle.ready() && !other.chunk_bytes());
  auto foreign = *handle.try_snapshot();
  auto positions = foreign.chunk_size(1);
  auto indices_size = foreign.chunk_size(2);
  check(positions && positions->stored == 36 && positions->decoded == 36 && indices_size &&
        indices_size->stored == 12 && indices_size->decoded == 12);
  check(!foreign.chunk_size(0) && !foreign.chunk_size(3) && !other.chunk_bytes());
  auto job = world2.spawn(other.read_chunk_async(foreign, 2));
  pump();
  check(job && job->ready() && std::move(*job).get()->view().size() == 12);
  check(read(foreign, 2).error() == asset::error::invalid);
  loose.request_stop();
  pump();
  check(loose.phase() == application_phase::stopped);
  auto scene = *m.acquire(asset::ref<scene_record>{c}, 4);
  drain();
  auto record = scene.try_snapshot();
  check(record && (*record)->geometry.id() == a && m.find_resident((*record)->geometry, 4));
  m.trim_chunks();
  auto geometry = *m.acquire((*record)->geometry, 4);
  auto image = *m.acquire(asset::ref<texture>{b}, 4);
  drain();
  check(geometry.ready() && image.ready() && m.chunk_bytes() == 0);
  auto snap = *geometry.try_snapshot();
  auto old = *image.try_snapshot();
  check(snap->vertices == 3 && snap->indices == 3 && old->width == 3 && old->levels == 2);
  check(read(old, 0).error() == asset::error::bounds &&
        read(old, 3).error() == asset::error::bounds);
  {
    auto pos = read(snap, 1);
    check(pos && pos->view().size() == 36 && m.chunk_bytes() == 36);
    auto idx = read(snap, 2);
    check(idx && idx->view().size() == 12 && idx->view()[8] == std::byte{2} &&
          m.chunk_bytes() == 48);
  }
  m.trim_chunks();
  check(!m.chunk_bytes());
  inputs[1].json = "P6\n1 1\n255\nXYZ";
  recipe settings{{4}, {}, {asset::encoding::json}};
#ifdef GNEISS_TEST_DEFLATE
  settings.compiler.deflate = true;
#endif
  auto second = tool.cook(inputs, settings, 2);
  check(bool(second));
  mount(*second, second->packed);
  drain();
  m.trim_chunks();
  auto updated = *image.try_snapshot();
  check(updated->levels == 1 && old->levels == 2);
  auto mip = read(old, 2);
  check(mip && mip->view()[0] == std::byte{'B'} && mip->view()[3] == std::byte{255} &&
        m.chunk_bytes() == 4);
  auto current = read(updated, 1);
  check(current && current->view()[0] == std::byte{'X'});
  check(bool(read(*geometry.try_snapshot(), 2)));
  m.trim_chunks();
  check(m.chunk_bytes() >= 8);
  // 包内最后一个资产的尾块损坏，不影响其描述和首块。
  auto third = tool.cook(std::span{inputs}.first(1), recipe{{4}}, 3);
  check(bool(third));
  auto packed = third->packed.view();
  std::vector<std::byte> damaged(packed.begin(), packed.end());
  damaged.back() ^= std::byte{1};
  mount(*third, io::bytes::copy(damaged));
  drain();
  auto broken = *geometry.try_snapshot();
  check(broken.revision() == 3 && read(broken, 1) &&
        read(broken, 2).error() == asset::error::corrupt);
  check(bool(read(snap, 2)));
  inputs[0].json =
      "v 0 0 0\nv 1 0 0\nv 0 1 0\ng lod0\nf 1 2 3\nf 1 3 2\ng lod1\nf 1 2 3\ng lod2\nf 1 3 2\n";
  inputs[1].json = "P6\n4 1\n255\nAAABBBCCCDDD";
  auto levels = tool.cook(inputs, recipe{{4}}, 4);
  check(bool(levels));
  mount(*levels, levels->packed);
  drain();
  auto restored = *m.acquire(asset::ref<texture>{b}, 4);
  drain();
  check(restored.ready() && geometry.ready());
  auto lod = w.spawn(asset::load_lods(m, *geometry.try_snapshot(), 1));
  auto mip_job = w.spawn(asset::load_mips(m, *restored.try_snapshot(), 1));
  drain();
  check(lod && lod->ready() && mip_job && mip_job->ready());
  auto resident = std::move(*lod).get();
  auto tail = std::move(*mip_job).get();
  check(resident && resident->select(0) == 0 && resident->select(1) == 2 && !resident->indices[1] &&
        resident->indices[0]->view().size() == 24);
  check(tail && tail->first == 1 && !tail->levels[0] && tail->levels[2]->view().size() == 4);
  inputs[0].json += "g lod4\nf 1 2 3\n";
  check(!tool.cook(inputs, recipe{{4}}, 5));
  auto partial = tool.cook(std::span{inputs}.subspan(1, 1), recipe{{4}}, 5);
  check(bool(partial));
  auto raw = partial->packed.view();
  std::vector<std::byte> corrupt(raw.begin(), raw.end());
  corrupt[corrupt.size() - 12] ^= std::byte{1};
  mount(*partial, io::bytes::copy(corrupt));
  drain();
  auto fallback = w.spawn(asset::load_mips(m, *restored.try_snapshot(), 0));
  drain();
  check(fallback && fallback->ready());
  auto result = std::move(*fallback).get();
  check(result && result->first == 2 && result->failure == asset::error::corrupt &&
        !result->levels[0] && !result->levels[1]);
  auto bad_lod = w.spawn(asset::load_lods(m, resident->version, 8));
  auto bad_level = w.spawn(asset::load_mips(m, tail->version, 3));
  drain();
  check(bad_lod && bad_lod->ready() && std::move(*bad_lod).get().error() == asset::error::bounds);
  check(bad_level && bad_level->ready() &&
        std::move(*bad_level).get().error() == asset::error::bounds);
  m.close();
  auto stopped = w.spawn(asset::load_mips(m, tail->version, 0));
  drain();
  check(stopped && stopped->ready() && std::move(*stopped).get().error() == asset::error::closed);
  check(read(old, 1).error() == asset::error::closed);
  app.request_stop();
  drain();
  check(app.phase() == application_phase::stopped && mip->view()[0] == std::byte{'B'});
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
  std::weak_ptr<const asset::package> previous;
  auto install = [&](std::uint64_t revision, asset::encoding format) {
    auto built = tool.cook(inputs, recipe{{4}, {}, {format}}, revision);
    check(bool(built));
    check(!split_packages(*built, 0));
    auto reject_split = [](const bundle& mixed) {
      auto result = split_packages(mixed, 1);
      check(!result && result.error() == problem::invalid_output);
    };
    auto mixed = *built;
    mixed.packed_index = built->loose_index;
    reject_split(mixed);
    auto other = pack(built->products, format, revision + 1);
    check(bool(other));
    mixed.packed_index = other->packed_index;
    reject_split(mixed);
    mixed = *built;
    auto bytes = built->packed.view();
    std::vector<std::byte> damaged(bytes.begin(), bytes.end());
    damaged[32] ^= std::byte{1};
    mixed.packed = io::bytes::copy(damaged);
    reject_split(mixed);
    mixed = *built;
    ++mixed.descriptor.size;
    reject_split(mixed);
    auto split = split_packages(*built, 1);
    check(split && split->files.size() == 2);
    auto open = [&](const package_set& set, caors::sha256_digest trusted) {
      std::vector<io::file_handle> files;
      for (auto& bytes : set.files)
        files.push_back(io::file_handle::memory(app.storage().state(), bytes));
      auto opened =
          w.spawn(asset::package::open_set_async(set.manifest, trusted, std::move(files)));
      drain();
      check(opened && opened->ready());
      return std::move(*opened).get();
    };
    auto trusted = *caors::sha256(split->manifest.view());
    check(open(*split, {}).error() == asset::error::corrupt);
    auto bad = *split;
    bad.files.pop_back();
    check(open(bad, trusted).error() == asset::error::wrong_target);
    bad = *split;
    bad.files[1] = bad.files[0];
    check(!open(bad, trusted));
    // 两个子包自身均有效，重复的资产键仍须在合并前拒绝。
    auto data = split->manifest.view();
    auto row = data.subspan(24, (data.size() - 24) / 2);
    std::vector<std::byte> duplicate(data.begin(), data.end());
    std::copy(row.begin(), row.end(),
              duplicate.begin() + 24 + static_cast<std::ptrdiff_t>(row.size()));
    bad.manifest = io::bytes::copy(duplicate);
    check(open(bad, *caors::sha256(duplicate)).error() == asset::error::invalid);
    bad = *split;
    duplicate.assign(data.begin(), data.end());
    duplicate[8] ^= std::byte{4};
    bad.manifest = io::bytes::copy(duplicate);
    check(open(bad, *caors::sha256(duplicate)).error() == asset::error::wrong_target);
    if (revision == 2) {
      auto live = m.find_resident(asset::ref<scene_record>{a}, 4);
      check(!previous.expired() && live && live->revision() == 1);
    }
    auto result = open(*split, trusted);
    check(result && m.install_package(*result));
    check(previous.expired() && m.install_package(*result).error() == asset::error::stale);
    previous = *result;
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
  m.collect();
  check(parent.ready() && m.chunk_bytes() == 0);
  parent.reset();
  check(m.collect() > 0 && !m.find_resident(asset::ref<scene_record>{a}, 4));
  check(m.resident_bytes() > 0 && (*old)->density == 1000);
  current.reset();
  check(m.resident_bytes() == sizeof(physics_material));
  app.request_stop();
  drain();
  check(app.phase() == application_phase::stopped && previous.expired() && (*old)->density == 1000);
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
  {
    cooker incremental{generation};
    auto chain = inputs;
    chain.push_back({caors::guid::v5(c, "source"), c, R"({"revision":1})"});
    auto before = incremental.cook(chain, settings, 1);
    chain.back().json = R"({"revision":2})";
    auto after = incremental.cook(chain, settings, 2);
    check(before && after && before->products.at({a, 5}) == after->products.at({a, 5}));
    chain[1].dependencies = chain[0].dependencies;
    chain[1].dependencies.resize(1);
    chain[1].dependencies.front().target.first = c;
    before = incremental.cook(chain, settings, 3);
    chain.back().json = R"({"revision":3})";
    after = incremental.cook(chain, settings, 4);
    check(before && after && before->products.at({a, 5}) != after->products.at({a, 5}) &&
          before->products.at({b, 5}) != after->products.at({b, 5}));
  }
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
namespace {
void write_import_scene(const std::filesystem::path& folder) {
  auto data = read_input(folder / "tree.glb", 16u << 20);
  auto meta = read_input(folder / "tree.glb.meta", 1u << 20);
  check(data && meta);
  auto identity = parse_identities(*meta);
  check(bool(identity));
  auto model = import_glb(*data, *identity);
  check(model && (*model)->prefabs.size() == 1);
  auto& [id, bytes] = *(*model)->prefabs.begin();
  auto types = build_generation();
  auto value = caors::serialization::json::decode(bytes);
  check(types && value);
  auto prefab = types->plan<scene::prefab_asset>()->construct(*value);
  check(prefab && prefab->try_cast<scene::prefab_asset>());
  const auto& child = prefab->try_cast<scene::prefab_asset>()->objects.at(1);
  const auto& pose = child.components.at(0);
  scene::object_graph level;
  for (auto instance : {a, b})
    level.prefab_instances.push_back({instance, asset::ref<scene::prefab_asset>{id}, {}});
  level.prefab_instances.front().overrides.push_back(
      {c, child.address,
       scene::property_override{pose.instance_id,
                                {caors::property_step{"translation"}, caors::property_step{"x"}},
                                caors::value{5.f},
                                pose.type}});
  // 首槽按属性覆盖，附加槽整组覆盖，禁止将图元下标当作持久身份。
  const auto& renderer = child.components.at(1);
  auto plan = types->plan<mesh_renderer_description>();
  mesh_renderer_description model_data{};
  check(plan && plan->restore_into(caors::meta::make_any_ref(plan->root_type(), model_data),
                                   renderer.data));
  check(model_data.additional_surfaces.size() == 1);
  std::swap(model_data.surface, model_data.additional_surfaces.front());
  auto swapped = plan->capture(caors::meta::make_any_ref(plan->root_type(), model_data));
  check(bool(swapped));
  for (auto name : {"surface", "additional_surfaces"}) {
    caors::value_path path{caors::property_step{name}};
    auto slot_value = caors::read_path(*swapped, path);
    check(bool(slot_value));
    level.prefab_instances.front().overrides.push_back(
        {caors::guid::v5(c, name), child.address,
         scene::property_override{renderer.instance_id, path, *slot_value, renderer.type}});
  }
  // 同一组覆盖放入 Variant，再由外层模板同时实例化 Variant 和原模板。
  auto save = [&](const char* name, scene::object_graph graph, caors::guid base) {
    auto path = folder / name;
    auto doc = scene::capture_document(scene::document_kind::prefab, std::move(graph), *types,
                                       asset::ref<scene::prefab_asset>{base});
    check(doc && stage_document(path, "", *doc) && recover_document(path));
    auto meta = path;
    meta += ".meta";
    auto ids = reconcile({}, std::array<std::string, 1>{"prefab"});
    check(ids && stage_identity(meta, {}, *ids) && recover_identity(meta));
    return asset::ref<scene::prefab_asset>{ids->entries.at("prefab").asset};
  };
  scene::object_graph variant;
  variant.overrides = level.prefab_instances.front().overrides;
  auto derived = save("derived.json", std::move(variant), id);
  scene::object_graph outer;
  outer.objects.push_back({{{}, c}, {}, 0, "root", true, {}});
  outer.prefab_instances.push_back({a, derived, {outer.objects.front().address}});
  outer.prefab_instances.push_back(
      {b, asset::ref<scene::prefab_asset>{id}, {outer.objects.front().address, 1}});
  auto container = save("outer.json", std::move(outer), {});
  scene::object_graph nested;
  nested.prefab_instances.push_back({c, container, {}});
  auto nested_doc = scene::capture_document(scene::document_kind::scene, std::move(nested), *types);
  auto nested_path = folder / "nested.json";
  check(nested_doc && stage_document(nested_path, "", *nested_doc) &&
        recover_document(nested_path));
  auto doc = scene::capture_document(scene::document_kind::scene, std::move(level), *types);
  auto path = folder / "level.json";
  check(doc && stage_document(path, "", *doc) && recover_document(path));
}
void check_import_scene(const std::filesystem::path& folder, caors::guid level, caors::guid child,
                        bool nested) {
  application app;
  check(app.start() == start_result::ready);
  auto& host = *app.project();
  auto& world = *host.create_world();
  auto read = [&](const char* name) {
    auto bytes = read_input(folder / name, 64u << 20);
    check(bool(bytes));
    return io::bytes::copy(std::as_bytes(std::span{*bytes}));
  };
  auto manifest = read("assets.gnms");
  std::vector<io::file_handle> files;
  files.push_back(io::file_handle::memory(app.storage().state(), read("part-0.gnpk")));
  auto drain = [&] {
    for (int i = 0; i < 64; ++i)
      app.poll();
  };
  auto opening = world.spawn(
      asset::package::open_set_async(manifest, *caors::sha256(manifest.view()), std::move(files)));
  drain();
  check(opening && opening->ready());
  auto package = std::move(*opening).get();
  check(package && host.assets().install_package(*package));
  auto spawning =
      scene::prepared::instantiate_async(host, world, asset::ref<scene::scene_asset>{level}, 1);
  drain();
  check(spawning && spawning->ready());
  auto live = std::move(*spawning).get();
  check(live && app.tick(std::chrono::milliseconds{0}));
  auto& entities = world.entities();
  auto find = [&](caors::guid instance) {
    scene::object_address address{{instance}, child};
    if (nested)
      address.instance_path.insert(address.instance_path.begin(), c);
    return live->find(entities, address);
  };
  auto left = find(a);
  auto right = find(b);
  check(left && right && left != right && entities.version<mesh_renderer>(left) &&
        entities.version<mesh_renderer>(right));
  auto bindings = [&](ecs::entity_id entity) {
    mesh_renderer_description saved{};
    check(entities.inspect<mesh_renderer>(entity, [&](const auto& value) {
      saved = ecs::component_traits<mesh_renderer>::capture(value);
    }));
    check(saved.additional_surfaces.size() == 1);
    return saved;
  };
  auto changed = bindings(left), original = bindings(right);
  check(original.surface.id() != original.additional_surfaces.front().id() &&
        changed.surface.id() == original.additional_surfaces.front().id() &&
        changed.additional_surfaces.front().id() == original.surface.id() &&
        changed.geometry.id() == original.geometry.id());
  check(entities.matrix(left) && (*entities.matrix(left))[3].x == 4.f && entities.matrix(right) &&
        (*entities.matrix(right))[3].x == 0.f);
  check(live->unload(entities));
  app.request_stop();
  drain();
}
}
int main(int argc, char** argv) {
  if (argc == 3 && std::string_view(argv[1]) == "--write-import-scene") {
    write_import_scene(argv[2]);
    return 0;
  }
  if ((argc == 5 || argc == 6) && std::string_view(argv[1]) == "--check-import-scene") {
    auto level = caors::guid::parse(argv[3]);
    auto prefab = caors::guid::parse(argv[4]);
    check(level && prefab);
    check_import_scene(argv[2], *level,
                       caors::guid::v5(*prefab, "22222222-aaaa-4222-8222-222222222222"), argc == 6);
    return 0;
  }
  if (argc == 3 && std::string_view(argv[1]) == "--check-collection") {
    auto data = read_input(argv[2], 16u << 20);
    check(data && !import_mesh(*data));
    auto group = import_glb(*data, {});
    check(group && (*group)->meshes.size() == 2 && (*group)->images.size() == 1);
    check((*group)->materials.empty());
    constexpr auto base = caors::guid::literal("4f2524f4-e7fa-4d0a-aa6d-8bbacd5803e9");
    auto pbr = import_glb(*data, (*group)->metadata, {}, base);
    check(pbr && (*pbr)->materials.size() == 2 && (*pbr)->metadata.revision == 2);
    // 最后一个网格只保留位置。网格本身合法，绑定默认 UV0 贴图时必须拒绝。
    auto missing_uv = *data;
    constexpr std::string_view attributes = R"(,"NORMAL":6,"TEXCOORD_0":7,"TANGENT":8)";
    auto start = missing_uv.rfind(attributes);
    check(start != std::string::npos);
    missing_uv.replace(start, attributes.size(), attributes.size(), ' ');
    check(bool(import_glb(missing_uv, {})));
    check(!import_glb(missing_uv, {}, {}, base));
    const auto& tagged = (*pbr)->metadata;
    check((*pbr)->prefabs.empty());
    check(parse_identities(encode_identities(tagged)) == tagged);
    auto body = tagged.entries.at("glb.material.44444444-4444-4444-8444-444444444444").asset;
    const auto& instance = (*pbr)->materials.at(body);
    auto tip = tagged.entries.at("glb.material.55555555-5555-4555-8555-555555555555").asset;
    const auto& translucent = (*pbr)->materials.at(tip);
    {
      auto hierarchy = [&](bool reorder, std::string renderer, bool transformed = false,
                           bool second_uv = false) {
        auto file = *data;
        if (transformed) {
          auto insert = [&](std::string_view key, std::string extra) {
            while (extra.size() % 4)
              extra += ' ';
            const auto pos = file.find(key);
            check(pos != std::string::npos);
            file.insert(pos, extra);
          };
          insert(R"("name":"Body")", R"("doubleSided":true,)");
          insert(
              R"("index":0},"baseColorFactor")",
              R"("extensions":{"KHR_texture_transform":{"texCoord":1,"offset":[0.25,0],"scale":[0.5,1],"rotation":0.125}},)");
          if (second_uv) {
            // 第一个图元用位置的 XY 作为独立 UV1，首顶点 V 与 UV0 不同。
            insert(R"(],"materials":[)",
                   R"(,{"bufferView":0,"componentType":5126,"type":"VEC2","count":72})");
            insert(R"("TEXCOORD_0":2)", R"("TEXCOORD_1":10,)");
            insert(R"("TEXCOORD_0":7)", R"("TEXCOORD_1":7,)");
          }
        }
        // 让分包和窗口验收也经过仅采样基础级的材质路径。
        file.replace(file.find("9987"), 4, "9729");
        constexpr std::string_view old = R"("nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}])";
        std::string parent =
            R"({"translation":[-1,-2,-3],"extras":{"gneiss_id":"11111111-aaaa-4111-8111-111111111111"},"children":[)" +
            std::to_string(reorder ? 0 : 1) + "]}";
        std::string child =
            R"({"mesh":0,"translation":[1,2,3],"extras":{"gneiss_id":"22222222-aaaa-4222-8222-222222222222","gneiss_renderer_id":")" +
            renderer + R"("},"name":")" + (reorder ? "new" : "old") + R"("})";
        std::string replacement =
            R"("nodes":[)" + (reorder ? child + "," + parent : parent + "," + child) +
            R"(],"scenes":[{"extras":{"gneiss_prefab_id":"33333333-aaaa-4333-8333-333333333333"},"nodes":[)" +
            std::to_string(reorder ? 1 : 0) + "]}]";
        while ((replacement.size() - old.size()) % 4)
          replacement += ' ';
        file.replace(file.find(old), old.size(), replacement);
        for (unsigned offset : {8u, 12u}) {
          std::uint32_t length{};
          for (unsigned i = 0; i < 4; ++i)
            length |= std::uint32_t(static_cast<unsigned char>(file[offset + i])) << (8 * i);
          length += static_cast<std::uint32_t>(file.size() - data->size());
          for (unsigned i = 0; i < 4; ++i)
            file[offset + i] = static_cast<char>(length >> (8 * i));
        }
        return file;
      };
      auto tree = hierarchy(false, body.string());
      auto dir = std::filesystem::path(argv[2]).parent_path();
      check(bool(std::ofstream(dir / "tree.glb", std::ios::binary) << tree));
      check(!import_glb(hierarchy(false, body.string(), true), tagged));
      auto transformed = hierarchy(false, body.string(), true, true);
      auto mapped = import_glb(transformed, tagged);
      check(bool(mapped));
      auto mesh_id = tagged.entries.at("glb.mesh.11111111-1111-4111-8111-111111111111").asset;
      const auto& stream = (*mapped)->meshes.at(mesh_id).chunks.front();
      auto vertex = stream.bytes.view();
      check(stream.usage == asset::semantic::positions_uv0_normal_tangent_uv1 &&
            vertex.size() == 96 * 56 &&
            std::ranges::equal(vertex.first(8), vertex.subspan(48, 8)) &&
            !std::ranges::equal(vertex.subspan(12, 8), vertex.subspan(48, 8)));
      const auto& surface = (*mapped)->materials.at(body);
      const auto slot = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa10");
      check(surface.sides == surface_sides::double_sided && surface.coordinates.size() == 1 &&
            surface.coordinates.at(slot) == texture_uv{1, {0.25f, 0.f}, {0.5f, 1.f}, 0.125f});
      auto record = encode_material(surface);
      check(bool(record));
      auto decoded = decode_material(*record);
      check(decoded && decoded->sides == surface.sides &&
            decoded->coordinates == surface.coordinates);
      auto invalid = surface;
      invalid.coordinates.at(slot).set = 2;
      check(!encode_material(invalid));
      check(bool(std::ofstream(dir / "mapped.glb", std::ios::binary) << transformed));
      // 交换两个完整图元，网格与材质的持久键和槽数都不变。
      auto swapped_tree = tree;
      auto begin = swapped_tree.find(R"({"attributes":)");
      auto middle = swapped_tree.find(R"(,{"attributes":)", begin);
      auto end = swapped_tree.find(']', middle);
      swapped_tree.replace(begin, end - begin,
                           tree.substr(middle + 1, end - middle - 1) + "," +
                               tree.substr(begin, middle - begin));
      check(bool(std::ofstream(dir / "swapped.glb", std::ios::binary) << swapped_tree));
      auto repeated = tree;
      repeated.replace(repeated.find(R"("material":1)"), 12, R"("material":0)");
      auto repeated_report = inspect_glb(repeated, tagged);
      const std::string first_material = "glb.material.44444444-4444-4444-8444-444444444444";
      check(repeated_report && repeated_report->find(first_material + " " + first_material +
                                                     "\n") != std::string::npos);
      auto renamed_tree = hierarchy(true, body.string());
      check(bool(std::ofstream(dir / "renamed.glb", std::ios::binary) << renamed_tree));
      renamed_tree.replace(renamed_tree.find("22222222-aaaa"), 8, "99999999");
      check(bool(std::ofstream(dir / "removed.glb", std::ios::binary) << renamed_tree));
      auto single = tree;
      single.replace(single.find(R"("mesh":0)"), 8, R"("mesh":1)");
      check(bool(std::ofstream(dir / "single.glb", std::ios::binary) << single));
      auto first = import_glb(tree, tagged);
      check(first && (*first)->prefabs.size() == 1);
      auto with_slots = [](std::string file) {
        const auto size = file.size();
        for (auto index : {"4", "9"}) {
          auto pos = file.find(std::string{R"("indices":)"} + index);
          std::string extra = std::string{R"("extras":{"gneiss_slot_id":")"} + index +
                              R"(0000000-aaaa-4111-8111-111111111111"},)";
          while (extra.size() % 4)
            extra += ' ';
          file.insert(pos, extra);
        }
        for (unsigned offset : {8u, 12u}) {
          std::uint32_t length{};
          for (unsigned i = 0; i < 4; ++i)
            length |= std::uint32_t(static_cast<unsigned char>(file[offset + i])) << (8 * i);
          length += static_cast<std::uint32_t>(file.size() - size);
          for (unsigned i = 0; i < 4; ++i)
            file[offset + i] = static_cast<char>(length >> (8 * i));
        }
        return file;
      };
      auto stable = with_slots(tree);
      auto reversed = with_slots(swapped_tree);
      check(bool(std::ofstream(dir / "stable.glb", std::ios::binary) << stable));
      check(bool(std::ofstream(dir / "reversed.glb", std::ios::binary) << reversed));
      auto initial = import_glb(stable, {}, {}, tagged.pbr_template);
      check(initial && (*initial)->metadata.slots.size() == 1);
      const auto& baseline = (*initial)->metadata;
      check(parse_identities(encode_identities(baseline)) == baseline);
      auto restored_order = import_glb(reversed, baseline);
      check(restored_order && (*restored_order)->metadata == baseline &&
            (*restored_order)->prefabs == (*initial)->prefabs);
      for (const auto& [id, model] : (*initial)->meshes) {
        const auto& rebuilt = (*restored_order)->meshes.at(id);
        check(model.chunks.size() == rebuilt.chunks.size());
        for (std::size_t i = 0; i < model.chunks.size(); ++i)
          check(std::ranges::equal(model.chunks[i].bytes.view(), rebuilt.chunks[i].bytes.view()));
      }
      std::string detail;
      check(!import_glb(tree, baseline, {}, {}, &detail) &&
            detail.find("缺少 40000000-aaaa") != std::string::npos &&
            detail.find("缺少 90000000-aaaa") != std::string::npos);
      auto report = inspect_glb(reversed, baseline, {}, &detail);
      check(report && detail.empty() && report->find("# slot-conflict") == std::string::npos);
      auto bad = stable;
      bad[bad.find("90000000-aaaa")] = '4';
      check(!inspect_glb(bad, baseline, {}, &detail) &&
            detail.find("mesh.0 图元 1 重复的 gneiss_slot_id 40000000-aaaa") != std::string::npos);
      bad[bad.find("40000000-aaaa")] = '8';
      check(!import_glb(bad, baseline, {}, {}, &detail) &&
            detail.find("缺少 90000000-aaaa") != std::string::npos &&
            detail.find("新增 80000000-aaaa") != std::string::npos &&
            detail.find("40000000-aaaa") == std::string::npos);
      auto replacement = reversed;
      replacement[replacement.find("90000000-aaaa")] = '8';
      check(bool(std::ofstream(dir / "slot-conflict.glb", std::ios::binary) << replacement));
      auto both = replacement;
      both[both.find("40000000-aaaa")] = '7';
      auto choices = inspect_glb(both, baseline);
      check(choices && !import_glb(both, baseline, *choices));
      auto suffix = std::string{"0000000-aaaa-4111-8111-111111111111"};
      choices->replace(choices->find('?'), 1, "7" + suffix);
      check(!import_glb(both, baseline, *choices));
      auto second_choice = choices->find('?');
      choices->replace(second_choice, 1, "7" + suffix);
      check(!import_glb(both, baseline, *choices));
      (*choices)[second_choice] = '8';
      auto migrated = import_glb(both, baseline, *choices);
      check(migrated && (*migrated)->prefabs == (*initial)->prefabs &&
            (*migrated)->metadata.revision == baseline.revision + 1 &&
            !import_glb(both, (*migrated)->metadata, *choices) &&
            !import_glb(replacement, baseline, *choices));
      bad.replace(bad.find("gneiss_slot_id"), 14, "ignore_slot_id");
      check(!import_glb(bad, {}, {}, tagged.pbr_template, &detail) &&
            detail.find("mesh.0 仅有 1/2") != std::string::npos);
      auto prefab_id = (*first)->prefabs.begin()->first;
      auto generation = build_generation();
      auto read = [&](const media_outputs& model) {
        auto json = caors::serialization::json::decode(model.prefabs.at(prefab_id));
        check(bool(json));
        auto restored = generation->plan<scene::prefab_asset>()->construct(*json);
        check(restored && restored->try_cast<scene::prefab_asset>());
        auto& records = restored->try_cast<scene::prefab_asset>()->objects;
        check(records.size() == 2 && records[1].parent == records[0].address &&
              records[1].components.size() == 2);
        auto restore = [&]<class T>(T& value, std::size_t index) {
          auto plan = generation->plan<T>();
          check(plan && plan->restore_into(caors::meta::make_any_ref(plan->root_type(), value),
                                           records[1].components[index].data));
        };
        caors::transform pose;
        restore(pose, 0);
        check(pose.translation == caors::vec3{1, 2, 3});
        mesh_renderer_description model_data{};
        restore(model_data, 1);
        check(model_data.geometry.id() ==
                  tagged.entries.at("glb.mesh.11111111-1111-4111-8111-111111111111").asset &&
              model_data.surface.id() == body && model_data.additional_surfaces.size() == 1 &&
              model_data.additional_surfaces.front().id() == tip);
        auto scan = scene::scan_references(records, *generation);
        check(scan && scan->components.size() == 3);
        return records[1];
      };
      auto original_node = read(**first);
      auto reordered = import_glb(hierarchy(true, body.string()), (*first)->metadata);
      check(reordered && (*reordered)->metadata == (*first)->metadata);
      auto renamed = read(**reordered);
      check(renamed.name == "new" && renamed.address == original_node.address &&
            renamed.components == original_node.components);
      auto new_renderer = hierarchy(true, tip.string());
      check(bool(std::ofstream(dir / "replaced.glb", std::ios::binary) << new_renderer));
      auto replaced = import_glb(new_renderer, (*first)->metadata);
      check(bool(replaced));
      auto changed_node = read(**replaced);
      check(changed_node.address == renamed.address &&
            changed_node.components[0] == renamed.components[0] &&
            changed_node.components[1].instance_id != renamed.components[1].instance_id);
      check(!import_glb(hierarchy(false, ""), (*first)->metadata));
    }
    auto color_id = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa01");
    check(instance.alpha == surface_alpha::opaque && translucent.alpha == surface_alpha::blend &&
          std::get<caors::vec4>(translucent.overrides.at(color_id)).w == 0.5f);
    auto encoded = encode_material(translucent);
    check(encoded && decode_material(*encoded)->alpha == surface_alpha::blend);
    auto masked = *data;
    masked.replace(masked.find(R"("BLEND")"), 7, R"("MASK" )");
    auto textured_mask = import_glb(masked, tagged);
    auto map_id = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa10");
    auto factors_id = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa03");
    check(textured_mask && (*textured_mask)->materials.at(tip).alpha == surface_alpha::mask &&
          (*textured_mask)->materials.at(tip).overrides.at(map_id) ==
              translucent.overrides.at(map_id) &&
          std::get<caors::vec4>((*textured_mask)->materials.at(tip).overrides.at(factors_id)).w ==
              0.4f);
    masked.replace(masked.rfind("baseColorTexture"), 16, "unusedTextureKey");
    auto mask = import_glb(masked, tagged);
    check(bool(mask));
    const auto& constant = (*mask)->materials.at(tip);
    check(constant.alpha == surface_alpha::mask &&
          std::get<caors::vec4>(constant.overrides.at(factors_id)).w == 0.4f);
    material_template without_maps{};
    for (const auto& [parameter, value] : constant.overrides)
      without_maps.parameters.push_back({parameter, {}, "", value});
    check(compatible_overrides(without_maps, constant));
    without_maps.parameters.push_back({tip, {}, "", asset::ref<texture>{body}});
    check(compatible_overrides(without_maps, constant));
    check(instance.base.id() == base && instance.overrides.size() == 5);
    auto field = [&](caors::guid key) -> const material_value& {
      return instance.overrides.at(key);
    };
    check(std::get<caors::vec4>(field(caors::guid::literal(
              "11a06555-0ee9-4bc8-94b9-a738c855aa01"))) == caors::vec4(.05f, .75f, 1.f, 1.f));
    check(std::get<caors::vec4>(field(caors::guid::literal(
              "11a06555-0ee9-4bc8-94b9-a738c855aa02"))) == caors::vec4(0.f, .01f, 0.f, .18f));
    check(std::get<caors::vec4>(field(caors::guid::literal(
              "11a06555-0ee9-4bc8-94b9-a738c855aa03"))) == caors::vec4(.32f, 1.f, 1.f, 0.f));
    auto image = std::get<asset::ref<texture>>(
        field(caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa10")));
    check(image.id() == (*group)->images.begin()->first);
    check(std::get<sampler_desc>(
              field(caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa11"))) ==
          sampler_desc::uniform(sampler_filter::linear));
    auto changed = *data;
    changed.replace(changed.find("33071"), 5, "10497");
    changed.replace(changed.find("33071"), 5, "33648");
    changed.replace(changed.find("9987"), 4, "9985");
    auto sample = [&](const std::string& input) {
      auto imported = import_glb(input, tagged);
      check(bool(imported));
      return std::get<sampler_desc>((*imported)->materials.at(body).overrides.at(
          caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa11")));
    };
    auto mixed = sample(changed);
    check(mixed.address_u == sampler_address::repeat &&
          mixed.address_v == sampler_address::mirror_repeat &&
          mixed.min_filter == sampler_filter::linear &&
          mixed.mag_filter == sampler_filter::linear &&
          mixed.mip_filter == sampler_filter::nearest);
    auto defaults = *data;
    defaults.replace(defaults.find(R"("sampler")"), 9, R"("ignored")");
    auto implicit = sample(defaults);
    check(implicit.address_u == sampler_address::repeat &&
          implicit.address_v == sampler_address::repeat);
    for (auto code : {"9728", "9729"}) {
      auto single = *data;
      single.replace(single.find("9987"), 4, code);
      auto desc = sample(single);
      check(desc.base_level_only && desc.mip_filter == sampler_filter::nearest &&
            desc.min_filter == (code[3] == '8' ? sampler_filter::nearest : sampler_filter::linear));
      auto saved = instance;
      auto sampler_id = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa11");
      saved.overrides[sampler_id] = desc;
      auto bytes = encode_material(saved);
      check(bytes &&
            std::get<sampler_desc>(decode_material(*bytes)->overrides.at(sampler_id)) == desc);
      desc.mip_filter = sampler_filter::linear;
      check(!desc.valid());
    }
    auto bad_factor = *data;
    bad_factor.replace(bad_factor.find("0.18", bad_factor.find("metallicFactor")), 4, "1.18");
    check(!import_glb(bad_factor, tagged));
    const auto& meta = (*group)->metadata;
    auto id = meta.entries.at("glb.mesh.11111111-1111-4111-8111-111111111111").asset;
    check((*group)->meshes.at(id).descriptor.vertices == 96);
    // 夹具将双图元晶体和独立尖端放在同一 BIN 中，交换完整对象而不修改其标识。
    auto first = data->find(R"({"primitives":)");
    auto second = data->find(R"({"primitives":)", first + 1);
    auto end = data->find("}}]", second);
    check(first < second && second < end && end != data->npos);
    auto reordered = data->substr(0, first) + data->substr(second, end + 2 - second) + "," +
                     data->substr(first, second - first - 1) + data->substr(end + 2);
    // 模拟无持久 ID 的第三方导出，两份文件具有同样的几何和图像，但网格顺序相反。
    auto untagged = [](std::string bytes) {
      for (auto pos = bytes.find("gneiss_id"); pos != bytes.npos; pos = bytes.find("gneiss_id"))
        bytes.replace(pos, 9, "export_id");
      return bytes;
    };
    auto plain = untagged(*data);
    auto moved = untagged(reordered);
    auto folder = std::filesystem::path(argv[2]).parent_path();
    check(bool(std::ofstream(folder / "plain.glb", std::ios::binary) << plain));
    check(bool(std::ofstream(folder / "moved.glb", std::ios::binary) << moved));
    auto ordinary_pbr = import_glb(plain, {}, {}, base);
    check(ordinary_pbr && (*ordinary_pbr)->metadata.locations.keys.contains("material.0"));
    check(!import_glb(moved, (*ordinary_pbr)->metadata));
    auto original = import_glb(plain, {});
    check(bool(original));
    const auto& before = (*original)->metadata;
    check(parse_identities(encode_identities(before)) == before);
    auto guid = [&](const char* locator) {
      return before.entries.at(before.locations.keys.at(locator).key).asset;
    };
    check(!import_glb(moved, before));
    auto report = inspect_glb(moved, before);
    check(report && report->find("# current mesh.1 " + before.locations.keys.at("mesh.0").hint) !=
                        report->npos);
    auto header = report->substr(0, report->find('\n') + 1);
    auto first_mesh = guid("mesh.0").string(), second_mesh = guid("mesh.1").string(),
         image_key = guid("image.0").string();
    auto choice = [&](auto x, auto y, auto z) {
      return header + "mesh.0 " + x + "\nmesh.1 " + y + "\nimage.0 " + z + "\n";
    };
    check(!import_glb(moved, before, *report));
    check(!import_glb(moved, before, choice(first_mesh, first_mesh, image_key)));
    check(!import_glb(moved, before, choice(image_key, first_mesh, second_mesh)));
    check(!import_glb(moved, before, choice("new", first_mesh, image_key)));
    check(!import_glb(plain, before, choice(second_mesh, first_mesh, image_key)));
    auto mapped = import_glb(moved, before, choice(second_mesh, first_mesh, image_key));
    check(mapped && (*mapped)->meshes.at(guid("mesh.0")).descriptor.vertices == 96 &&
          (*mapped)->metadata.entries == before.entries && (*mapped)->metadata.revision == 2);
    check(!import_glb(moved, (*mapped)->metadata, choice(second_mesh, first_mesh, image_key)));
    auto replaced = import_glb(
        moved, before, choice("new", first_mesh, image_key) + "remove " + second_mesh + "\n");
    check(replaced &&
          (*replaced)->metadata.entries.at(before.locations.keys.at("mesh.1").key).removed);
    auto stable = import_glb(reordered, tagged);
    check(stable && (*stable)->metadata == tagged &&
          (*stable)->materials.at(body).base == instance.base);
    auto again = import_glb(reordered, meta);
    check(again && (*again)->metadata == meta && (*again)->meshes.at(id).descriptor.vertices == 96);
    auto duplicate = *data;
    duplicate.replace(data->find("author_id"), 9, "gneiss_id");
    check(!import_glb(duplicate, meta));
    duplicate = *data;
    duplicate.replace(data->rfind("22222222-"), 36, "11111111-1111-4111-8111-111111111111");
    check(!import_glb(duplicate, meta));
    auto missing = *data;
    missing[missing.find("gneiss_id")] = 'x';
    check(!import_glb(missing, meta));
    check(bool(import_glb(missing, {})));
    auto broken = *data;
    broken[broken.find("\x89PNG")] = 0;
    check(!import_glb(broken, meta));
    application app;
    check(app.start() == start_result::ready);
    cooker tool{app.project()->reflection()};
    std::vector<source_input> rows;
    for (auto& [key, row] : meta.entries)
      rows.push_back({meta.source,
                      row.asset,
                      {},
                      {},
                      key.starts_with("glb.mesh.") ? kind::geometry : kind::image,
                      *group});
    check(bool(tool.cook(rows, recipe{{7}}, 1)));
    rows.back().group = *again;
    check(!tool.cook(rows, recipe{{7}}, 2));
    rows.pop_back();
    check(!tool.cook(rows, recipe{{7}}, 2));
    return 0;
  }
  if (argc == 3 && std::string_view(argv[1]) == "--check-glb") {
    auto data = read_input(argv[2], 16u << 20);
    check(data && data->size() > 28);
    auto model = import_mesh(*data);
    check(model && model->descriptor.vertices == 96 && model->descriptor.indices == 96 &&
          model->chunks.size() == 2);
    auto v = model->chunks[0].bytes.view();
    auto i = model->chunks[1].bytes.view();
    check(model->chunks[0].usage == asset::semantic::positions_uv0_normal_tangent &&
          model->chunks[1].usage == asset::semantic::section_indices);
    // 保留首个顶点的 V=0 与切线 w=-1。第二图元从局部索引 0 重定位到 72。
    check(v.size() == 96 * 48 && v[19] == std::byte{0} && v[47] == std::byte{0xbf});
    check(i.size() == 98 * 4 && i[72 * 4] == std::byte{72} && i[96 * 4] == std::byte{72} &&
          i[97 * 4] == std::byte{96});
    auto bad_index = *data;
    bad_index.back() = 1;
    check(!import_mesh(bad_index));
    auto bad_tangent = *data;
    auto bin = bad_tangent.find(std::string_view{"BIN\0", 4});
    check(bin != std::string::npos && bin + 52 <= bad_tangent.size());
    bad_tangent[bin + 4 + 47] = 0;
    check(!import_mesh(bad_tangent));
    data->pop_back();
    check(!import_mesh(*data));
    return 0;
  }
  if (argc == 2 && std::string_view(argv[1]) == "--write-graphs") {
    scene_packages(true);
    return 0;
  }
#if GNEISS_HAS_AUDIO_DEVICE
  // 手动探测默认播放设备，只提交静音，常规测试使用显式空设备。
  if (argc == 2 && std::string_view(argv[1]) == "--probe-output") {
    application host;
    check(host.start() == start_result::ready);
    auto* context = host.audio(48000);
    bool opened = context && context->start_device();
    if (opened) {
      std::this_thread::sleep_for(std::chrono::milliseconds{50});
      context->stop_device();
    }
    host.request_stop();
    while (host.phase() != application_phase::stopped)
      host.poll();
    std::cout << (opened ? "播放设备启动和关闭成功" : "默认播放设备不可用") << std::endl;
    return opened ? 0 : 1;
  }
#endif
  scene_packages();
  mesh_prefab();
  nested_scene_package();
  audio_assets();
  shader_packages();
  streaming();
  mixed_bundle();
  sidecars();
  graphs();
  builds();
}
