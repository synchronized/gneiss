// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "../support/async_editor_save.hpp"
#include "../support/movement_editor.hpp"
#include "documents/commands/editor_command_history.hpp"
#include "documents/commands/prefab_authoring.hpp"
#include "documents/components/component_registration.hpp"
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/engine/resource/asset_file.hpp>
#include <gneiss/engine/resource/scene/prefab_description.hpp>
#include <cstdio>
#include <fstream>
#include <source_location>
namespace e = gneiss;
namespace ed = gneiss::editor;
using namespace gneiss::test_support;
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok)
    throw std::runtime_error("Prefab 作者操作失败，行=" + std::to_string(at.line()));
}
std::string text(const std::vector<std::byte>& data) {
  return {reinterpret_cast<const char*>(data.data()), data.size()};
}
void write(const std::filesystem::path& path, std::string_view value) {
  std::ofstream stream(path, std::ios::binary);
  stream << value;
  check(bool(stream));
}
int main() try {
  const auto registry = e::create_engine_registry(register_movement_meta);
  check(registry.ok());
  check(e::register_scene_component(operations()).ok());
  check(gneiss::editor::register_component_editor(movement_editor()).ok());
  const auto id = [](std::uint8_t value) { return e::guid::from_bytes({89, value}); };
  e::prefab_description source;
  source.uuid = id(1);
  source.root_uuid = id(2);
  e::game_object_description root;
  root.uuid = id(2);
  root.name = "Source Root";
  source.objects.push_back(root);
  auto child = root;
  child.uuid = id(3);
  child.parent.object = root.uuid;
  child.components.set(movement_description{});
  child.components.set(
      *gneiss::editor::default_component_description(*registry, e::camera_description::type_guid));
  source.objects.push_back(child);
  e::scene_description scene;
  scene.uuid = id(4);
  e::game_object_description first;
  first.uuid = id(5);
  first.name = "Instance Root";
  first.transform.translation.x = 8;
  first.prefab.emplace();
  first.prefab->uri = "asset://prefabs/source.prefab.json";
  first.prefab->component_overrides.push_back(
      {root.uuid, movement_description::type_guid,
       e::make_component_description(movement_description{4}), e::guid::generate()});
  first.prefab->component_overrides.push_back(
      {child.uuid,
       e::camera_description::type_guid,
       {},
       child.components.identity(*registry, e::camera_description::type_guid)});
  first.prefab->overrides.push_back(
      {.key = {.target = {.source_node_uuid = child.uuid,
                          .target_type_guid = movement_description::type_guid,
                          .component_uuid = child.components.identity(
                              *registry, movement_description::type_guid)},
               .path = {e::property_id{3}, e::property_id{1}}},
       .operation = e::value{6.0F}});
  scene.objects.push_back(first);
  auto second = first;
  second.uuid = id(6);
  second.prefab->overrides.clear();
  second.prefab->component_overrides.clear();
  scene.objects.push_back(second);
  auto own = root;
  own.uuid = id(7);
  own.parent = {first.uuid, child.uuid};
  scene.objects.push_back(own);
  const e::serialization::write_context writer{*registry};
  const e::serialization::read_context reader{*registry};
  const auto prefab_json = text(*gneiss::asset_file::serialize_bytes(writer, source));
  const auto scene_json = text(*gneiss::asset_file::serialize_bytes(writer, scene));
  auto entries = ed::describe_prefab_overrides(*registry, *first.prefab, source);
  check(entries && entries->size() == 3);
  check((*entries)[0].label.find("acceleration") != std::string::npos);
  const auto decode_changes = [&reader](const auto& changes) {
    const auto& json = *changes.front().replacement;
    return gneiss::asset_file::deserialize<e::scene_description>(
        reader, std::as_bytes(std::span{json.data(), json.size()}));
  };
  auto restore_component =
      ed::prepare_restore_prefab_component(*registry, scene_json, "scenes/main.scene.json",
                                           first.uuid, child.uuid, movement_description::type_guid);
  check(bool(restore_component));
  auto component_restored = decode_changes(*restore_component);
  check(component_restored && component_restored->objects[0].prefab->overrides.empty() &&
        component_restored->objects[0].prefab->component_overrides.size() == 2);
  auto restore_added =
      ed::prepare_restore_prefab_component(*registry, scene_json, "scenes/main.scene.json",
                                           first.uuid, root.uuid, movement_description::type_guid);
  check(bool(restore_added));
  auto added_restored = decode_changes(*restore_added);
  check(added_restored && added_restored->objects[0].prefab->overrides.size() == 1 &&
        added_restored->objects[0].prefab->component_overrides.size() == 1);
  auto restore_all =
      ed::prepare_restore_prefab(*registry, scene_json, "scenes/main.scene.json", first.uuid);
  check(restore_all && restore_all->size() == 1);
  auto restored = decode_changes(*restore_all);
  check(restored && restored->objects[0].prefab->overrides.empty() &&
        restored->objects[0].prefab->component_overrides.empty());
  check(restored->objects[0].name == first.name &&
        restored->objects[0].transform.translation.x == 8);
  check(restored->objects[2].parent.object == first.uuid);
  for (const auto& entry : *entries) {
    auto single = ed::prepare_restore_prefab(*registry, scene_json, "scenes/main.scene.json",
                                             first.uuid, &entry);
    check(bool(single));
    auto decoded = decode_changes(*single);
    check(decoded && decoded->objects[0].prefab->overrides.size() == (entry.component ? 1U : 0U));
    check(decoded->objects[0].prefab->component_overrides.size() == (entry.component ? 1U : 2U));
    check(ed::prepare_restore_prefab(*registry, *single->front().replacement,
                                     "scenes/main.scene.json", first.uuid, &entry)
              .error() == e::error::not_found);
  }
  check(ed::prepare_restore_prefab(*registry, *restore_all->front().replacement,
                                   "scenes/main.scene.json", first.uuid)
            .error() == e::error::not_ready);
  check(
      ed::prepare_restore_prefab(*registry, scene_json, "scenes/main.scene.json", id(90)).error() ==
      e::error::not_found);
  ed::apply_prefab_author_request apply{.scene_path = "scenes/main.scene.json",
                                        .prefab_path = "prefabs/source.prefab.json",
                                        .prefab_uri = first.prefab->uri,
                                        .instance_uuid = first.uuid};
  const std::array mappings{ed::unpack_prefab_uuid_mapping{root.uuid, id(8)},
                            ed::unpack_prefab_uuid_mapping{child.uuid, id(9)}};
  ed::unpack_prefab_author_request unpack{.scene_path = apply.scene_path,
                                          .prefab_uri = apply.prefab_uri,
                                          .instance_uuid = first.uuid,
                                          .node_mappings = mappings};
  std::vector<ed::author_document_change> changes;
  e::scene_diagnostic diagnostic;
  check(ed::prepare_unpack_prefab(*registry, scene_json, prefab_json, unpack, changes, &diagnostic)
            .ok());
  check(changes.size() == 1 && *changes[0].baseline == scene_json);
  const auto& unpacked_json = *changes[0].replacement;
  auto unpacked = gneiss::asset_file::deserialize<e::scene_description>(
      reader, std::as_bytes(std::span{unpacked_json.data(), unpacked_json.size()}));
  check(unpacked && unpacked->objects.size() == 4);
  auto find = [](auto& objects, e::guid uuid) -> auto& {
    auto found = std::ranges::find(objects, uuid, &e::game_object_description::uuid);
    check(found != objects.end());
    return *found;
  };
  const auto& unpacked_root = find(unpacked->objects, id(8));
  const auto& unpacked_child = find(unpacked->objects, id(9));
  check(!unpacked_root.prefab && unpacked_root.name == first.name &&
        unpacked_root.transform.translation.x == 8);
  check(unpacked_root.components.get<movement_description>()->speed == 4);
  check(unpacked_child.parent.object == id(8) &&
        !unpacked_child.components.get<e::camera_description>());
  check(unpacked_child.components.get<movement_description>()->settings.acceleration == 6);
  check(find(unpacked->objects, own.uuid).parent == e::object_address{id(9), {}});
  check(find(unpacked->objects, second.uuid).prefab.has_value());
  ed::apply_prefab_author_plan plan;
  check(
      ed::prepare_apply_prefab(*registry, scene_json, prefab_json, apply, plan, &diagnostic).ok());
  check(plan.changes.size() == 2 && plan.affected_instance_uuids.size() == 2);
  auto applied = gneiss::asset_file::deserialize<e::prefab_description>(
      reader, std::as_bytes(std::span{plan.changes[0].replacement->data(),
                                      plan.changes[0].replacement->size()}));
  check(applied && applied->objects[0].components.get<movement_description>()->speed == 4);
  check(applied->objects[0].name == root.name && applied->objects[0].transform.translation.x == 0);
  check(!applied->objects[1].components.get<e::camera_description>() &&
        applied->objects[1].components.get<movement_description>()->settings.acceleration == 6);
  const auto successful_plan = plan;
  auto conflict = scene;
  conflict.objects[1].prefab->component_overrides.push_back(
      {root.uuid, movement_description::type_guid,
       e::make_component_description(movement_description{}), e::guid::generate()});
  check(ed::prepare_apply_prefab(*registry,
                                 text(*gneiss::asset_file::serialize_bytes(writer, conflict)),
                                 prefab_json, apply, plan, &diagnostic) == e::error::invalid_state);
  check(plan.changes.empty() && diagnostic.path.find(second.uuid.string()) != std::string::npos &&
        diagnostic.path.find(root.uuid.string()) != std::string::npos);
  conflict = scene;
  conflict.objects[1].prefab->overrides.push_back(
      {.key = {.target = {.source_node_uuid = child.uuid,
                          .target_type_guid = e::camera_description::type_guid,
                          .component_uuid = child.components.identity(
                              *registry, e::camera_description::type_guid)},
               .path = {e::property_id{1}, e::property_id{1}}},
       .operation = e::value{0.8F}});
  check(ed::prepare_apply_prefab(*registry,
                                 text(*gneiss::asset_file::serialize_bytes(writer, conflict)),
                                 prefab_json, apply, plan, &diagnostic) == e::error::not_found);
  check(plan.changes.empty() && diagnostic.path.find(second.uuid.string()) != std::string::npos);
  auto missing = source;
  missing.objects.pop_back();
  check(ed::prepare_unpack_prefab(*registry, scene_json,
                                  text(*gneiss::asset_file::serialize_bytes(writer, missing)),
                                  unpack, changes, &diagnostic)
            .failed() &&
        changes.empty());
  check(ed::prepare_unpack_prefab(*registry, scene_json, prefab_json, unpack, changes).ok());
  // 实际 World 的解包、快照撤销/重做、保存再加载。
  const auto directory =
      std::filesystem::temp_directory_path() /
      ("gneiss-prefab-operations-" +
       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(directory / "scenes");
  std::filesystem::create_directories(directory / "prefabs");
  write(directory / "scenes/main.scene.json", scene_json);
  write(directory / "prefabs/source.prefab.json", prefab_json);
  author_scene editing;
  check(editing.open(*registry, directory, "asset://scenes/main.scene.json"));
  ed::scene_document_snapshot before, after;
  {
    auto captured = ed::capture_scene_document(*editing.application, editing.document);
    check(bool(captured));
    before = std::move(*captured);
  }
  // 缺少来源网格时仅返回依赖清单；调用方补齐后才能采用，现有场景不变。
  auto needs_assets = before;
  auto mesh_source = std::make_shared<e::prefab_description>(source);
  mesh_source->objects[0].components.set(e::mesh_component_description{
      "asset://meshes/missing.gneiss-mesh", "asset://materials/missing.material.json"});
  auto frozen_source = e::capture_prefab_record(*registry, *mesh_source);
  check(frozen_source.has_value());
  needs_assets.prefabs.at(first.prefab->uri).content = std::move(*frozen_source);
  // 冻结后修改源内存不能改变历史版本。
  mesh_source->objects[0].components.erase(e::mesh_component_description::type_guid);
  auto unresolved = ed::prepare_scene_document(needs_assets, *restore_all);
  check(unresolved && unresolved->missing.size() == 2 && unresolved->snapshot.assets.empty());
  check(bool(editing.document.find_prefab_root(first.uuid)));
  {
    auto prepared = ed::prepare_scene_document(before, changes);
    check(prepared && prepared->missing.empty());
    after = std::move(prepared->snapshot);
  }
  ed::editor_command_history history;
  check(history
            .execute({.label = "解包",
                      .undo =
                          [&] {
                            return ed::restore_scene_document(*editing.application,
                                                              editing.document, before);
                          },
                      .redo =
                          [&] {
                            return ed::restore_scene_document(*editing.application,
                                                              editing.document, after);
                          },
                      .merge_key = {}})
            .ok());
  check(editing.document.find_prefab_root(first.uuid).failed() &&
        editing.document.find_node(id(8)));
  check(bool(history.undo().ok() && editing.document.find_prefab_root(first.uuid)));
  check(bool(history.redo().ok() && editing.document.find_node(id(8))));
  check(save_document(editing.document, directory).ok());
  check(history.clear().ok());
  editing.document.close();
  editing.application.reset();
  check(editing.open(*registry, directory, "asset://scenes/main.scene.json"));
  auto loaded_root = editing.document.find_node(id(8));
  check(bool(loaded_root));
  check(editing.document.components(loaded_root->node)->get<movement_description>()->speed == 4);
  auto loaded_child = editing.document.find_node(id(9));
  check(bool(loaded_child));
  check(!editing.document.components(loaded_child->node)->get<e::camera_description>());
  editing.document.close();
  editing.application.reset();
  // 整个实例恢复复用场景快照，撤销保留覆盖，重做及保存恢复来源组件。
  write(directory / "scenes/main.scene.json", scene_json);
  check(editing.open(*registry, directory, "asset://scenes/main.scene.json"));
  {
    auto captured = ed::capture_scene_document(*editing.application, editing.document);
    check(bool(captured));
    before = std::move(*captured);
  }
  {
    auto prepared = ed::prepare_scene_document(before, *restore_all);
    check(prepared && prepared->missing.empty());
    after = std::move(prepared->snapshot);
  }
  check(history
            .execute({.label = "恢复实例覆盖",
                      .undo =
                          [&] {
                            return ed::restore_scene_document(*editing.application,
                                                              editing.document, before);
                          },
                      .redo =
                          [&] {
                            return ed::restore_scene_document(*editing.application,
                                                              editing.document, after);
                          },
                      .merge_key = {}})
            .ok());
  const auto root_movement = [&] {
    return editing.document.components(editing.document.find_prefab_root(first.uuid)->node)
               ->get<movement_description>() != nullptr;
  };
  check(!root_movement());
  check(history.undo().ok() && root_movement());
  check(history.redo().ok() && !root_movement());
  check(save_document(editing.document, directory).ok());
  check(history.clear().ok());
  editing.document.close();
  editing.application.reset();
  check(editing.open(*registry, directory, "asset://scenes/main.scene.json"));
  check(!root_movement());
  auto restored_child = editing.document.find_prefab_source(first.uuid, child.uuid);
  check(bool(restored_child));
  auto restored_components = editing.document.components(restored_child->node);
  check(restored_components->get<e::camera_description>());
  check(restored_components->get<movement_description>()->settings.acceleration ==
        movement_description{}.settings.acceleration);
  editing.document.close();
  editing.application.reset();
  // Apply 独立保存来源；父场景仅变更内存，正常保存后重新加载两实例。
  write(directory / "scenes/main.scene.json", scene_json);
  check(editing.open(*registry, directory, "asset://scenes/main.scene.json"));
  check(editing.apply(successful_plan.changes, true));
  check(editing.document
            .capture_component_override(editing.document.find_prefab_root(first.uuid)->node,
                                        movement_description::type_guid)
            ->added == std::nullopt);
  check(editing.document.components(editing.document.find_prefab_root(second.uuid)->node)
            ->get<movement_description>()
            ->speed == 4);
  check(save_document(editing.document, directory).ok());
  editing.document.close();
  editing.application.reset();
  check(editing.open(*registry, directory, "asset://scenes/main.scene.json"));
  check(editing.document.components(editing.document.find_prefab_root(second.uuid)->node)
            ->get<movement_description>()
            ->speed == 4);
  editing.document.close();
  editing.application.reset();
  std::filesystem::remove_all(directory);
  return 0;
} catch (const std::exception& failure) {
  std::fprintf(stderr, "%s\n", failure.what());
  return 1;
}
