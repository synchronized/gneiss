// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../../support/movement_component.hpp"
#include <gneiss/engine/core/meta/view.hpp>
#include <gneiss/engine/core/meta/cap/reference.hpp>
#include "../../support/value_result.hpp"
#include "documents/prefab_edit.hpp"
#include "resource/scene/detail/scene_asset_access.hpp"
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>
#include <gneiss/engine/core/meta/resolve_path.hpp>
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/engine/function/scene/prefab_property_override.hpp>

#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/core/serialization/reference_snapshot.hpp>
#include <gneiss/engine/core/serialization/value.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <vector>

namespace {
bool prefab_asset_snapshot(const gneiss::meta::registry_ref& registry) {
  using namespace gneiss;
  constexpr std::string_view uri = "asset://prefab/source.gneiss";
  ref<const prefab> resource{detail::scene_asset_access::make<prefab>(
      {.source = {}, .uri = std::string(uri)}, make_ref<const prefab_description>())};
  const meta::registry_ref native{};
  const auto slot = meta::resolve<ref<const prefab>>(native).capability<meta::cap::reference>();
  auto bound = meta::view(native, std::as_const(resource)).as_reference();
  if (!slot || slot.element_type() != meta::resolve<prefab>(native) || !bound ||
      bound->owner().get() != resource.get())
    return false;
  const auto type = meta::resolve<prefab>(registry);
  if (!type.capability<serialization::cap::reference_snapshot>())
    return false;

  auto snapshot = serialization::capture_value(serialization::write_context{registry}, resource);
  if (!snapshot)
    return false;
  const auto* external = std::get_if<asset_reference_value>(&snapshot->payload);
  if (!external || external->type != type.guid() || external->uri != uri)
    return false;
  const auto unresolved = serialization::restore_value<ref<const prefab>>(
      serialization::read_context{registry}, *snapshot);
  if (unresolved || unresolved.error().error != error::invalid_state)
    return false;

  struct resolver final : serialization::reference_resolver {
    ref<const prefab> resource;
    result<ref<void>, serialization::diagnostic> resolve(type_id type, std::string_view uri,
                                                         std::string_view path) override {
      if (type != runtime_type_of<prefab>() || uri != resource->source().uri || !path.empty())
        return serialization::diagnostic{.error = error::invalid_argument};
      return resource.alias<void>(const_cast<prefab*>(resource.get()));
    }
  } references;
  references.resource = resource;
  const auto restored = serialization::restore_value<ref<const prefab>>(
      serialization::read_context{registry, references}, *snapshot);
  if (!restored || *restored != resource)
    return false;

  ref<const prefab> invalid{detail::scene_asset_access::make<prefab>(
      {.source = {}, .uri = "invalid URI"}, make_ref<const prefab_description>())};
  const auto invalid_snapshot =
      serialization::capture_value(serialization::write_context{registry}, invalid);
  const auto empty_snapshot =
      serialization::capture_value(serialization::write_context{registry}, ref<const prefab>{});
  return !invalid_snapshot && invalid_snapshot.error().error == error::invalid_argument &&
         empty_snapshot && empty_snapshot->kind() == value_kind::invalid;
}

const auto source_a = *gneiss::guid::parse("20000000-0000-4000-8000-000000000001");
const auto source_b = *gneiss::guid::parse("20000000-0000-4000-8000-000000000002");

[[nodiscard]] gneiss::prefab_property_override
make_translation(const gneiss::meta::registry_ref& registry, gneiss::guid source_node,
                 gneiss::math::vector3 value) {
  return {.key = {.target = {.source_node_uuid = source_node,
                             .target_type_guid = gneiss::math::transform::type_guid},
                  .path = {gneiss::meta::resolve<gneiss::math::transform>(registry)
                               .capability<gneiss::meta::cap::object>()
                               .find_property("translation")
                               .id()}},
          .operation = gneiss::value{.payload = value}};
}

} // namespace

int main() {
  const auto published =
      gneiss::create_engine_registry(gneiss::test_support::register_movement_meta);
  if (!published)
    return 1;
  const auto& registry = *published;
  const gneiss::serialization::read_context reader{registry};
  const gneiss::serialization::write_context writer{registry};
  if (gneiss::register_scene_component(gneiss::test_support::operations()).failed())
    return 1;
  if (!prefab_asset_snapshot(registry))
    return 58;

  // 编辑回调异常必须传播，候选的修改不得污染来源或组件集合。
  {
    using namespace gneiss;
    using gneiss::test_support::movement_description;
    component_descriptions components;
    components.set(movement_description{1});
    const auto original = *components.find(registry, movement_description::type_guid);
    bool propagated = false;
    try {
      (void)components.update<movement_description>(registry, [](auto& candidate) {
        candidate.speed = 99;
        throw std::bad_alloc{};
      });
    } catch (const std::bad_alloc&) {
      propagated = true;
    }
    if (!propagated || components.get<movement_description>()->speed != 1 ||
        *components.find(registry, movement_description::type_guid) != original)
      return 180;
    propagated = false;
    try {
      (void)modify_component(registry, original, [](meta::instance candidate) -> error {
        auto speed = candidate.template capability<gneiss::meta::cap::object>()->member(
            gneiss::property_id{1});
        if (!speed || speed->set(value{99.0F}).failed())
          return error::invalid_argument;
        throw std::runtime_error("测试编辑回调异常");
      });
    } catch (const std::runtime_error&) {
      propagated = true;
    }
    if (!propagated || original->get<movement_description>()->speed != 1)
      return 181;
    if (components
            .update<movement_description>(registry, [](auto& candidate) { candidate.speed = 2; })
            .failed() ||
        components.get<movement_description>()->speed != 2)
      return 182;
  }

  // 同一地址跨插入、删除其他元素和重排仍定位原 UUID；丢失和重号明确失败。
  {
    using namespace gneiss;
    scene_description scene;
    game_object_description a, b, c;
    a.uuid = source_a;
    a.name = "a";
    b.uuid = source_b;
    b.name = "b";
    c.uuid = guid::literal("212e2248-11bb-4565-a0c7-1e15b965a3ad");
    scene.objects = {a, b};
    const gneiss::property_path path{gneiss::property_id{2}, source_b, gneiss::property_id{2}};
    const auto read = [&]() -> result<value> {
      auto root = meta::view(registry, std::as_const(scene));
      auto leaf = meta::resolve_path(root, path, true);
      return leaf ? leaf->read_value() : result<value>{leaf.error()};
    };
    if (!read() || std::get<std::string>(read()->payload) != "b")
      return 40;
    scene.objects.insert(scene.objects.begin(), c);
    std::ranges::reverse(scene.objects);
    if (!read() || std::get<std::string>(read()->payload) != "b")
      return 41;
    std::erase_if(scene.objects, [&](const auto& v) { return v.uuid == source_a; });
    if (!read())
      return 42;
    scene.objects.push_back(b);
    if (read().error() != error::invalid_argument)
      return 43;
    scene.objects.pop_back();
    std::erase_if(scene.objects, [&](const auto& v) { return v.uuid == source_b; });
    if (read().error() != error::not_found)
      return 44;
    scene.objects.push_back(b);
    scene.objects.front().uuid = {};
    if (read().error() != error::invalid_argument)
      return 45;
    auto root = meta::view(registry, std::as_const(scene));
    const gneiss::property_path index{gneiss::property_id{2}, std::size_t{0}};
    if (meta::resolve_path(root, index, true).error() != error::unsupported)
      return 46;
    if (!meta::resolve_path(root, index))
      return 47;
    std::map<std::string, float> mapping{{"a/b", 3.0F}};
    auto map = meta::view(registry, mapping);
    const gneiss::property_path map_path{std::string("a/b")};
    auto leaf = meta::resolve_path(map, map_path, true);
    if (!leaf || leaf->set(value{4.0F}).failed() || mapping["a/b"] != 4)
      return 48;
  }
  // 实际 Prefab 列表通过稳定身份重排、删除、新增；文件保持操作顺序。
  {
    using namespace gneiss;
    using gneiss::test_support::movement_description;
    const auto component_id = guid::generate();
    const auto third = guid::literal("49386fe2-09cb-42d8-92de-eeb021178b4b");
    movement_description original;
    original.waypoints = {{source_a, 1}, {source_b, 2}};
    auto changed = original;
    changed.waypoints = {{source_b, 20}, {third, 3}};
    auto a = meta::view(registry, std::as_const(original)),
         b = meta::view(registry, std::as_const(changed));
    auto before = serialization::capture_value(writer, a),
         after = serialization::capture_value(writer, b);
    if (!before || !after)
      return 70;
    auto edits = diff_values(*before, *after);
    if (!edits || edits->size() != 3)
      return 71;
    prefab_reference_description reference{.uri = "asset://waypoints.prefab", .overrides = {}};
    for (const auto& edit : *edits)
      reference.overrides.push_back(
          {{{source_b, movement_description::type_guid, component_id}, edit.path}, edit.operation});
    auto encoded = serialization::json::encode(writer, reference);
    if (!encoded)
      return 72;
    auto decoded = serialization::json::decode<prefab_reference_description>(
        reader, std::string_view{*encoded});
    if (!decoded)
      return 73;
    prefab_description source;
    source.root_uuid = source_a;
    game_object_description root, child;
    root.uuid = source_a;
    child.uuid = source_b;
    child.parent.object = source_a;
    original.uuid = component_id;
    if (child.components.replace({make_component_description(original)}).failed())
      return 79;
    source.objects = {root, child};
    prefab_description output;
    if (prepare_prefab_reference(registry, source, *decoded, output).failed() ||
        output.objects[1].components.get<movement_description>()->waypoints != changed.waypoints ||
        source.objects[1].components.get<movement_description>()->waypoints != original.waypoints)
      return 74;
    // 后一条编辑允许定位前一条 insert 刚创建的元素。
    decoded->overrides.push_back(
        {.key = {.target = {source_b, movement_description::type_guid, component_id},
                 .path = {gneiss::property_id{5}, changed.waypoints.back().uuid,
                          gneiss::property_id{2}}},
         .operation = value{42.0F}});
    if (prepare_prefab_reference(registry, source, *decoded, output).failed() ||
        output.objects[1].components.get<movement_description>()->waypoints.back().distance != 42)
      return 75;
  }
  // 来源变化保留无效覆盖；同一组件内的独立编辑仍然生效。
  {
    using namespace gneiss;
    using gneiss::test_support::movement_description;
    constexpr auto element = guid::literal("ced4a670-7729-4f65-911d-aebfd4b7400a");
    constexpr auto missing = guid::literal("6b929783-6346-4ce7-ad7c-a7dd143a602b");
    prefab_description source;
    source.root_uuid = source_a;
    game_object_description root, child;
    root.uuid = source_a;
    child.uuid = source_b;
    child.parent.object = source_a;
    movement_description movement;
    movement.waypoints = {{element, 1}};
    child.components.set(movement);
    source.objects = {root, child};
    prefab_reference_description reference;
    const prefab_property_target target{
        source_b, movement_description::type_guid,
        child.components.identity(registry, movement_description::type_guid)};
    reference.overrides = {
        {{target, {gneiss::property_id{5}}}, move_value_operation{element, missing}},
        {{target, {gneiss::property_id{5}, element, gneiss::property_id{2}}}, value{7.0F}},
        {{target, {gneiss::property_id{5}}}, erase_value_operation{missing}},
        {{{missing, movement_description::type_guid}, {gneiss::property_id{1}}}, value{8.0F}},
        {{target, {gneiss::property_id{1}}}, value{4.0F}}};
    auto replayed = replay_prefab_reference(registry, source, reference);
    if (!replayed || replayed->conflicts.size() != 2 || replayed->conflicts[0].index != 0 ||
        replayed->conflicts[1].index != 3 || replayed->conflicts[0].diagnostic.path.empty() ||
        reference.overrides.size() != 5)
      return 76;
    const auto* current = replayed->description.objects[1].components.get<movement_description>();
    if (current->speed != 4 || current->waypoints[0].distance != 7 ||
        source.objects[1].components.get<movement_description>()->speed != 1)
      return 77;
    // 同一组件跨字段约束失败，只保留来源组件；另一对象的修改仍然生效。
    reference.overrides = {
        {{target, {gneiss::property_id{3}, gneiss::property_id{1}}}, value{1000.0F}},
        make_translation(registry, source_b, {8, 0, 0})};
    replayed = replay_prefab_reference(registry, source, reference);
    if (!replayed || replayed->conflicts.size() != 1 || replayed->conflicts[0].index != 0 ||
        replayed->description.objects[1].transform.translation.x != 8 ||
        replayed->description.objects[1]
                .components.get<movement_description>()
                ->settings.acceleration != 1)
      return 78;
  }
  // 快照复制不共享原数据；列表长度可改变，应用失败不修改输出。
  {
    using namespace gneiss;
    using gneiss::test_support::movement_description;
    movement_description movement;
    auto view = meta::view(registry, std::as_const(movement));
    auto samples =
        view.template capability<gneiss::meta::cap::object>()->member(gneiss::property_id{4});
    auto before = serialization::capture_value(writer, samples->as_const());
    movement.samples = {8, 9, 10};
    auto after = serialization::capture_value(writer, samples->as_const());
    if (!before || !after)
      return 50;
    prefab_property_override change{.key = {.target = {source_b, movement_description::type_guid},
                                            .path = {gneiss::property_id{4}}},
                                    .operation = *after};
    movement.samples.clear();
    prefab_description source;
    source.root_uuid = source_a;
    game_object_description root, child;
    root.uuid = source_a;
    child.uuid = source_b;
    child.parent.object = source_a;
    child.components.set(movement_description{});
    source.objects = {root, child};
    prefab_description output;
    change.key.target.component_uuid =
        child.components.identity(registry, movement_description::type_guid);
    std::vector<prefab_property_override> changes;
    if (set_prefab_property_override(registry, changes, change, *before).failed())
      return 51;
    if (prepare_prefab_description(registry, source, changes, output).failed())
      return 52;
    if (output.objects[1].components.get<movement_description>()->samples !=
            std::vector<float>{8, 9, 10} ||
        source.objects[1].components.get<movement_description>()->samples.size() != 2)
      return 53;
    auto bytes = serialization::json::encode_bytes(writer, changes.front());
    if (!bytes)
      return 54;
    auto copy = serialization::json::decode<prefab_property_override>(reader, *bytes);
    if (!copy || copy->operation != changes.front().operation)
      return 54;
    changes.front().operation = value{sequence_value{sequence_value_data{{value{true}}}}};
    if (prepare_prefab_description(registry, source, changes, output).ok() ||
        output.objects[1].components.get<movement_description>()->samples.size() != 3)
      return 55;
    changes.front() = change;
    changes.front().key.path.emplace_back(std::size_t{1});
    changes.front().operation = value{2.0F};
    if (validate_prefab_property_override(registry, changes.front()) != error::unsupported)
      return 56;
    changes = {change};
    if (set_prefab_property_override(registry, changes, change, *after).failed() ||
        !changes.empty())
      return 57;
  }

  {
    using namespace gneiss;
    auto original = make_translation(registry, source_a, {1, 2, 3});
    original.key.path = {gneiss::property_id{2}, std::size_t{3}, std::string("a/b"), source_b};
    auto bytes = gneiss::serialization::json::encode_bytes(writer, original);
    if (!bytes)
      return 30;
    auto copy = gneiss::serialization::json::decode<prefab_property_override>(reader, *bytes);
    if (!copy || copy->key != original.key || copy->operation != original.operation)
      return 31;
    const std::string json(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    if (json.find(R"("$kind":"property")") == std::string::npos ||
        json.find(R"("$kind":"index")") == std::string::npos ||
        json.find(R"("$kind":"key")") == std::string::npos ||
        json.find(R"("$kind":"element")") == std::string::npos ||
        json.find(R"("key":)") == std::string::npos)
      return 32;
  }

  {
    using namespace gneiss;
    auto invalid = make_translation(registry, source_a, {1, 2, 3});
    invalid.operation = value{ref<meta::object>{}};
    if (validate_prefab_property_override(registry, invalid) != error::invalid_argument)
      return 33;
  }

  // 共享计算保留其他节点覆盖；恢复原值删除稀疏记录，失败不修改输入。
  {
    using namespace gneiss;
    const mesh_component_description original{"asset://base.mesh", "asset://base.material"};
    const mesh_component_description replacement{"asset://next.mesh", "asset://next.material"};
    const std::vector existing{make_translation(registry, source_b, {1, 2, 3})};
    auto changed = gneiss::editor::prepare_mesh_component_overrides(
        registry, source_a, source_b, original, replacement, existing);
    if (!changed || changed->size() != 3 || existing.size() != 1)
      return 20;
    auto restored = gneiss::editor::prepare_mesh_component_overrides(registry, source_a, source_b,
                                                                     original, original, *changed);
    if (!restored || restored->size() != 1 ||
        restored->front().key.target.source_node_uuid != source_b)
      return 21;
    auto invalid = gneiss::editor::prepare_mesh_component_overrides(
        registry, {}, source_b, original, replacement, existing);
    if (invalid || invalid.error() != error::invalid_argument || existing.size() != 1)
      return 22;
  }

  std::vector<gneiss::prefab_property_override> overrides;
  const gneiss::value source{.payload = gneiss::math::vector3{0.0F, 0.0F, 0.0F}};
  auto second = make_translation(registry, source_b, {2.0F, 0.0F, 0.0F});
  auto first = make_translation(registry, source_a, {1.0F, 0.0F, 0.0F});
  if (gneiss::validate_prefab_property_override(registry, first) != gneiss::error::success ||
      gneiss::set_prefab_property_override(registry, overrides, second, source) !=
          gneiss::error::success ||
      gneiss::set_prefab_property_override(registry, overrides, first, source) !=
          gneiss::error::success ||
      overrides.size() != 2U || overrides[0].key.target.source_node_uuid != source_b ||
      overrides[1].key.target.source_node_uuid != source_a) {
    return 2;
  }

  auto updated = make_translation(registry, source_a, {3.0F, 0.0F, 0.0F});
  if (gneiss::set_prefab_property_override(registry, overrides, updated, source) !=
          gneiss::error::success ||
      overrides.size() != 2U ||
      std::get<gneiss::math::vector3>(overrides[1].replacement().payload)[0] != 3.0F) {
    return 3;
  }

  auto restored = make_translation(registry, source_a, {-0.0F, 0.0F, 0.0F});
  if (gneiss::set_prefab_property_override(registry, overrides, restored, source) !=
          gneiss::error::success ||
      overrides.size() != 1U || overrides[0].key.target.source_node_uuid != source_b) {
    return 4;
  }

  auto wrong_type = make_translation(registry, source_a, {1.0F, 0.0F, 0.0F});
  wrong_type.operation = gneiss::value{1.0F};
  auto invalid_address = make_translation(registry, {}, {1.0F, 0.0F, 0.0F});
  auto non_finite =
      make_translation(registry, source_a, {std::numeric_limits<float>::quiet_NaN(), 0.0F, 0.0F});
  if (gneiss::validate_prefab_property_override(registry, wrong_type) !=
          gneiss::error::invalid_argument ||
      gneiss::validate_prefab_property_override(registry, invalid_address) !=
          gneiss::error::invalid_argument ||
      gneiss::validate_prefab_property_override(registry, non_finite) !=
          gneiss::error::invalid_argument) {
    return 5;
  }

  gneiss::prefab_property_override read_only{
      .key = {.target = {.source_node_uuid = source_a,
                         .target_type_guid = gneiss::camera_description::type_guid},
              .path = {gneiss::property_id{4}}},
      .operation = gneiss::value{.payload = true}};
  if (gneiss::validate_prefab_property_override(registry, read_only) !=
      gneiss::error::invalid_argument) {
    return 6;
  }

  auto missing = make_translation(registry, source_a, {1.0F, 0.0F, 0.0F});
  missing.key.path.front() = gneiss::property_id{999};
  if (gneiss::validate_prefab_property_override(registry, missing) != gneiss::error::not_found) {
    return 7;
  }

  return 0;
}
