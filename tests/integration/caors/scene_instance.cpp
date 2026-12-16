// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/scene_instance.hpp"
#include "resource/scene/resolver.hpp"
#include <caors/integration/math_type_declaration.h>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <iostream>
#include <source_location>

namespace {
using namespace gneiss;
using namespace gneiss::scene;
using namespace std::chrono_literals;
namespace ser = caors::serialization;
void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok) {
    std::cerr << "场景检查失败 " << where.line() << std::endl;
    std::abort();
  }
}
constexpr auto weight_type = caors::stable_type_id::literal("3b7455f3-c761-478e-9955-891ff78fb52b");
constexpr auto root = guid::literal("c93bb069-37ec-4cb2-86f1-82d9fbabbd3c");
constexpr auto child = guid::literal("23748ace-a2a1-4861-8052-fafca9c8c7f1");
constexpr auto left = guid::literal("02142f60-4307-42b1-a555-8ba917dda5e7");
constexpr auto right = guid::literal("9c8449b8-6e78-466f-a405-9beccc68df92");
constexpr auto component = guid::literal("badfa71f-a298-41f3-a152-1ba092cc319a");
struct weight {
  int amount;
};
bool register_types(caors::meta::registry_builder& builder) {
  return !builder.type<weight>(weight_type)
              .property<&weight::amount>("amount")(ser::field{.required = true})
              .capability<ecs::component>(
                  {ecs::component_adapter::describe<weight>(ecs::component_role::authoring, true)})
              .metadata(ser::record{})
              .commit()
              .failed();
}
object_record object(guid id) { return {{{}, id}, {}, 0, "节点", true, {}}; }
void structural(const prefab_asset& prefab) {
  auto invalid = prefab;
  invalid.objects.front().parent.reset();
  check(!encode(invalid));
  invalid = prefab;
  invalid.objects.back().parent = object_address{{}, child};
  check(!encode(invalid));
  invalid = prefab;
  invalid.objects.front().parent = object_address{{}, left};
  check(!encode(invalid));
  invalid = prefab;
  invalid.objects.front().address.object_id = root;
  check(!encode(invalid));
  invalid = prefab;
  auto copy = invalid.objects.front().components.front();
  copy.instance_id = right;
  invalid.objects.front().components.push_back(copy);
  check(!encode(invalid));
}
void roundtrip(project_host& host, const prefab_asset& prefab, const scene_asset& source) {
  auto gen = host.reflection();
  auto packed = encode(source);
  check(bool(packed));
  auto text = ser::json::encode(*packed);
  check(bool(text));
  auto decoded = ser::json::decode(std::string_view{text->data(), text->size()});
  check(decoded && *decoded == *packed);
  auto built = gen->plan<scene_asset>()->construct(*decoded);
  check(built && built->try_cast<scene_asset>() &&
        built->try_cast<scene_asset>()->objects == source.objects);
  check(!gen->plan<prefab_asset>()->construct(*decoded));
  auto binary = ser::messagepack::encode(*encode(prefab));
  check(bool(binary));
  auto value = ser::messagepack::decode(binary->view());
  check(bool(value));
  auto result = gen->plan<prefab_asset>()->construct(*value);
  check(result && result->try_cast<prefab_asset>() &&
        result->try_cast<prefab_asset>()->objects == prefab.objects);
}
void composition(application& app, world_runtime& world, const prefab_asset& prefab) {
  using ref = asset::ref<prefab_asset>;
  auto& host = *app.project();
  auto& data = world.entities();
  prefab_library library;
  library[left].contents.objects = prefab.objects;
  library[right].base = ref{left};
  auto& changes = library[right].contents.overrides;
  auto plan = host.reflection()->plan<weight>();
  const weight new_weight{8};
  auto replacement = plan->capture(caors::meta::make_any_ref(plan->root_type(), new_weight));
  check(bool(replacement));
  changes.push_back({component,
                     {{}, child},
                     property_override{component,
                                       {caors::property_step{"amount"}},
                                       replacement->find_field("amount")->content}});
  document doc;
  doc.instances = {{left, ref{left}, {}}, {right, ref{right}, {}}};
  auto resolved = resolve_scene(doc, library);
  check(resolved && resolved->objects.size() == 4);
  auto staged = prepared::prepare(host, world, *resolved);
  check(staged && staged->commit(data));
  auto live = staged->view();
  auto old = live.find(data, object_address{{right}, child});
  check(data.inspect<weight>(old, [](auto& v) { check(v.amount == 8); }));
  auto other = live.find(data, object_address{{left}, child});
  check(data.inspect<weight>(other, [](auto& v) { check(v.amount == 3); }));
  auto link = live.bound(data, {{right}, root}, component);
  check(link && link->entity == old && link->component);
  auto back = live.bound(data, {{right}, child}, component);
  check(back && !back->component && back->entity == data.parent(old));
  check(data.remove<weight>(old) && data.install(old, weight{9}) &&
        !live.bound(data, {{right}, root}, component));
  doc.overrides.push_back(
      {root, {{right}, root}, bind_reference{component, {{{left}, child}, component}}});
  auto rebound = resolve_scene(doc, library);
  check(bool(rebound));
  auto update = prepared::prepare_replacement(host, world, *rebound, live);
  auto stale = prepared::prepare_replacement(host, world, *resolved, live);
  check(update && stale && update->commit(data) && !data.alive(old) && !stale->commit(data));
  auto next = update->view();
  auto outer = next.bound(data, {{right}, root}, component);
  check(outer && outer->entity == next.find(data, object_address{{left}, child}) &&
        next.unload(data));
  doc.overrides.push_back({child, {{left}, root}, remove_subtree{}});
  auto dangling = resolve_scene(doc, library);
  check(!dangling && dangling.error().reason == conflict::reference);
  doc.overrides.erase(doc.overrides.begin());
  auto removed = resolve_scene(doc, library);
  check(removed && removed->objects.size() == 2);
  changes.front().target.object_id = component;
  auto missing = resolve_prefab(ref{right}, library);
  check(!missing && missing.error().entry == component &&
        library[left].contents.objects == prefab.objects);
  library[left].contents.instances.push_back({root, ref{right}, {}});
  auto cycle = resolve_prefab(ref{right}, library);
  check(!cycle && cycle.error().reason == conflict::cycle);
  library.erase(left);
  check(!resolve_scene(doc, library));
}
void additive(application& app, world_runtime& world, const scene_asset& source) {
  auto& host = *app.project();
  auto& data = world.entities();
  auto& other = host.create_world()->entities();
  auto a = prepared::prepare(host, world, source), b = prepared::prepare(host, world, source);
  check(a && b && !a->commit(other));
  auto first = a->view(), second = b->view();
  check(!first.id() && a->commit(data) && !a->commit(data) && b->commit(data));
  check(first.id() && second.id() && first.id() != second.id());
  object_address x{{left}, child}, y{{right}, child}, base{{}, root};
  auto e = first.find(data, x), f = first.find(data, y);
  check(e && f && e != f && e != second.find(data, x) && !first.find(other, x));
  check(first.resolve(data, x, origin::local, {{}, child}) == e);
  check(first.resolve(data, x, origin::document, y) == f);
  check(!first.resolve(data, x, origin::local, y));
  auto parent = first.find(data, base);
  check(data.matrix(e) && (*data.matrix(e))[3].x == 6.f);
  check(data.children(parent) == std::vector{data.parent(f), data.parent(e)});
  check(first.authored_roots(data).size() == 2);
  check(data.inspect<object_info>(e,
                                  [](auto& info) { check(!info.enabled && info.name == "节点"); }));
  auto address = component_address{x, component};
  auto stamp = first.find(data, address);
  check(stamp && data.replace(*stamp, weight{4}) &&
        first.find(data, address)->revision != stamp->revision);
  check(data.remove<weight>(e) && data.install(e, weight{5}) && !first.find(data, address));
  auto survivor = second.find(data, x);
  check(!first.unload(other) && first.unload(data) && !first.unload(data) && !data.alive(e) &&
        data.alive(survivor));
  check(data.inspect<weight>(survivor, [](const weight& v) { check(v.amount == 3); }));
  auto invalid = source;
  invalid.objects.back().components.push_back({left, caors::stable_type_id{right}, {}});
  check(!prepared::prepare(host, world, invalid) && data.alive(survivor));
  auto cancelled = prepared::prepare_replacement(host, world, source, second);
  check(cancelled && cancelled->submit() == ecs::admission::accepted &&
        cancelled->submit() == ecs::admission::empty);
  check(cancelled->view().cancel() && app.tick(0ms) && !cancelled->view().id());
  auto broken = source;
  auto plan = host.reflection()->plan<caors::transform>();
  caors::transform pose;
  pose.rotation = {0, 0, 0, 0};
  auto bad = plan->capture(caors::meta::make_any_ref(plan->root_type(), pose));
  check(bool(bad));
  broken.objects.back().components.front().data = *bad;
  auto rollback = prepared::prepare_replacement(host, world, broken, second);
  check(rollback && !rollback->commit(data) &&
        rollback->view().status() == ecs::outcome::rejected && data.alive(survivor));
  pose = caors::transform{};
  pose.scale.x = 1e30f;
  auto huge = plan->capture(caors::meta::make_any_ref(plan->root_type(), pose));
  check(bool(huge));
  broken.objects.front().components.front().data = *huge;
  broken.objects.back().components.front().data = *huge;
  auto overflow = prepared::prepare_replacement(host, world, broken, second);
  check(overflow && !overflow->commit(data) &&
        overflow->view().status() == ecs::outcome::rejected && data.alive(survivor));
  check(data.transfer(survivor, left) && !second.find(data, x));
  check(second.unload(data) && data.alive(survivor) && data.destroy_members(left));
}
void loading(application& app, world_runtime& world, const scene_asset& scene,
             const prefab_asset& prefab) {
  auto& host = *app.project();
  auto text = ser::json::encode(*encode(scene));
  auto binary = ser::messagepack::encode(*encode(prefab));
  check(text && binary);
  auto json = std::as_bytes(std::span{text->data(), text->size()});
  auto files = vfs::memory(
      app.storage(), {{"level", io::bytes::copy(json)}, {"unit", io::bytes::copy(binary->view())}});
  check(files && host.files().mount("res://", 0, *files));
  check(bool(host.assets().set_source(left, {scene_asset::type, 1, "res://level", json.size()})));
  check(
      bool(host.assets().set_source(right, {prefab_asset::type, 1, "res://unit",
                                            binary->view().size(), asset::encoding::messagepack})));
  auto first = prepared::instantiate_async(host, world, asset::ref<scene_asset>{left});
  auto second = prepared::instantiate_async(host, world, asset::ref<prefab_asset>{right});
  check(first && second);
  for (int i = 0; i < 16; ++i)
    app.poll();
  check(first->ready() && second->ready());
  check(host.assets().resident_bytes() ==
        sizeof(scene_asset) + sizeof(prefab_asset) + json.size() + binary->view().size());
  auto loaded = std::move(*first).get(), unit = std::move(*second).get();
  check(loaded && unit && !loaded->id() && !unit->id());
  check(app.tick(0ms) && loaded->id() && unit->id());
  check(loaded->authored_roots(world.entities()).size() == 2 &&
        unit->authored_roots(world.entities()).size() == 1);
  check(loaded->unload(world.entities()) && unit->unload(world.entities()));
}
}
int main() {
  application app;
  check(app.start(register_types) == start_result::ready);
  auto& host = *app.project();
  auto& world = *host.create_world();
  auto plan = host.reflection()->plan<weight>();
  const weight data{3};
  auto value = plan->capture(caors::meta::make_any_ref(plan->root_type(), data));
  check(bool(value));
  prefab_asset prefab{{object(child), object(root)}};
  prefab.objects.front().parent = object_address{{}, root};
  prefab.objects.front().enabled = false;
  prefab.objects.front().components.push_back({component, weight_type, *value});
  auto transform_plan = host.reflection()->plan<caors::transform>();
  check(bool(transform_plan));
  caors::transform tr;
  tr.translation.x = 3.f;
  auto transform_value =
      transform_plan->capture(caors::meta::make_any_ref(transform_plan->root_type(), tr));
  check(bool(transform_value));
  prefab.objects.back().components.push_back(
      {right, transform_plan->root_type().stable_id(), *transform_value});
  prefab.objects.back().links[component] = {{{}, child}, component};
  prefab.objects.front().links[component] = {{{}, root}, {}};
  structural(prefab);
  composition(app, world, prefab);
  scene_asset source{{object(root), object(child)}};
  source.objects.front().components = prefab.objects.back().components;
  check(append_prefab(source.objects, prefab, left, object_address{{}, root}, 4));
  check(append_prefab(source.objects, prefab, right, object_address{{}, root}, 1));
  check(!append_prefab(source.objects, prefab, right) && source.objects.size() == 6);
  roundtrip(host, prefab, source);
  additive(app, world, source);
  loading(app, world, source, prefab);
  auto pending = prepared::prepare(host, world, prefab);
  check(pending && pending->submit() == ecs::admission::accepted);
  app.request_stop();
  app.poll();
  check(pending->view().status() == ecs::outcome::cancelled && !pending->view().id());
}
