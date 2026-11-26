// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../support/document_prefab.hpp"
#include "../support/scene_instantiation.hpp"
#include "../support/value_result.hpp"
#include "documents/commands/author_property_edit.hpp"
#include "documents/scene_document_edit.hpp"
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/engine/function/scene/camera_selection.hpp>
#include <gneiss/engine/function/scene/components.hpp>
#include <gneiss/engine/function/scene/composition.hpp>
#include <gneiss/engine/function/scene/instantiation.hpp>
#include <gneiss/engine/function/scene/world.hpp>
#include <gneiss/engine/resource/asset_file.hpp>
#include <gneiss/engine/resource/scene.hpp>

#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/rid.hpp>
#include <gneiss/engine/core/meta/type.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
int camera_edits(gneiss::editor::scene_edit_session& session, gneiss::entity_id ordinary) {
  namespace e = gneiss;
  namespace ed = gneiss::editor;
  using p = e::property_id;
  auto& world = *session.scene_handle().owner();
  const auto ordinary_uuid = session.selected_node()->uuid;
  if (session.set_camera(ordinary, {{1.0F, 0.1F, 100.0F}}).failed())
    return 31;
  const auto stable_entity = session.find_node(ordinary_uuid)->entity;
  ed::editor_command_history history;
  ed::component_edit_target target{.object_uuid = ordinary_uuid,
                                   .component_type = e::camera_description::type_guid};
  ed::property_edit edit{.path = {p{1}, p{2}}, .data = e::value{2.0F}};
  if (ed::edit_component_description(session, history, world, target, edit, 1).failed())
    return 32;
  auto read = [&](gneiss::entity_id entity) {
    const auto* camera = world.find(entity).try_component<gneiss::camera_component>();
    if (!camera)
      throw std::runtime_error("读取相机组件失败");
    // 历史操作可能替换组件，只返回设置副本，不跨撤销/重做保存借用。
    return camera->settings;
  };

  if (read(session.find_node(ordinary_uuid)->entity).near_plane != 2.0F ||
      history.undo().failed() ||
      read(session.find_node(ordinary_uuid)->entity).near_plane != 0.1F || history.redo().failed())
    return 33;
  if (session.find_node(ordinary_uuid)->entity != stable_entity ||
      session.find_node(ordinary_uuid)->node != ordinary)
    return 41;
  edit.data = e::value{200.0F};
  if (ed::edit_component_description(session, history, world, target, edit, 2) !=
          e::error::invalid_argument ||
      read(session.find_node(ordinary_uuid)->entity).near_plane != 2.0F || history.size() != 1)
    return 34;
  edit.path = {p{4}};
  edit.data = e::value{true};
  if (ed::edit_component_description(session, history, world, target, edit, 3) !=
      e::error::unsupported)
    return 35;
  // 整体替换允许 near/far 一起改变，不产生无效的中间相机。
  edit.path = {p{1}};
  edit.object_type = e::runtime_type_of<e::math::camera_settings>();
  edit.object =
      e::make_ref<e::math::camera_settings>(e::math::camera_settings{1.2F, 200.0F, 400.0F});
  if (ed::edit_component_description(session, history, world, target, edit, 4).failed() ||
      read(session.find_node(ordinary_uuid)->entity).far_plane != 400.0F)
    return 36;

  edit.object_type = e::runtime_type_of<e::camera_description>();
  edit.object = gneiss::make_ref<e::camera_description>();
  if (ed::edit_component_description(session, history, world, target, edit, 4) !=
          e::error::invalid_argument ||
      read(session.find_node(ordinary_uuid)->entity).far_plane != 400.0F)
    return 49;
  gneiss::entity_id other_camera;
  if (session.create_node("active", {}, other_camera).failed() ||
      session.set_camera(other_camera, {{1.0F, 0.1F, 100.0F}, true}).failed())
    return 50;
  if (gneiss::set_active_camera(world, gneiss::entity_id{other_camera.get()}).failed())
    return 50;
  gneiss::entity_id active_before, active_after;
  if (gneiss::get_active_camera(world, active_before).failed() ||
      history.undo() != e::error::invalid_state ||
      gneiss::get_active_camera(world, active_after).failed() || active_before != active_after)
    return 51;
  auto source = std::make_shared<e::prefab_description>();
  if (ed::make_editor_uuid(source->uuid).failed() ||
      ed::make_editor_uuid(source->root_uuid).failed())
    return 37;
  e::game_object_description root;
  root.uuid = source->root_uuid;
  root.name = "camera";
  root.components.set(e::camera_description{{1.0F, 0.1F, 100.0F}, true});
  source->objects.push_back(root);
  e::game_object_description child;
  if (ed::make_editor_uuid(child.uuid).failed())
    return 52;
  child.name = "child";
  child.parent.object = source->root_uuid;
  child.transform.translation.x = 1;
  source->objects.push_back(child);
  e::game_object_description author;
  if (ed::make_editor_uuid(author.uuid).failed())
    return 38;
  author.name = "instance";
  author.prefab.emplace();
  author.prefab->uri = "asset://camera.prefab.json";
  gneiss::entity_id prefab_root;
  const std::array<gneiss::editor::scene_mesh_binding, 2> bindings{};
  if (gneiss::test_support::take_value(
          gneiss::test_support::place_document_prefab(session, author, e::prefab_asset_ref{source},
                                                      bindings, false),
          prefab_root)
          .failed() ||
      session.validate_selection().failed())
    return 39;
  ed::component_edit_target prefab_target{.instance_uuid = author.uuid,
                                          .source_uuid = source->root_uuid,
                                          .component_type = e::camera_description::type_guid};
  const auto prefab_node = session.find_prefab_source(author.uuid, source->root_uuid);
  if (!prefab_node)
    return 40;
  auto prefab_entity = prefab_node->entity;
  // 来源标记主相机，但运行时已切到别处；编辑 fov 不应生成 is_primary 覆盖。
  if (session.set_camera(other_camera, {{1.0F, 0.1F, 100.0F}, true}).failed())
    return 60;
  ed::editor_command_history prefab_history;
  edit = {.path = {p{1}, p{1}}, .data = e::value{1.3F}};
  if (ed::edit_component_description(session, prefab_history, world, prefab_target, edit, 5)
          .failed() ||
      read(prefab_entity).fov != 1.3F ||
      source->objects[0].components.get<e::camera_description>()->settings.fov != 1.0F)
    return 41;
  auto snapshot = [&]() {
    std::string json;
    if (gneiss::test_support::assign_value(session.serialize(), json).failed())
      throw std::runtime_error("serialize");
    auto decoded = gneiss::asset_file::deserialize<e::scene_description>(
        e::serialization::read_context{session.registry()},
        std::as_bytes(std::span{json.data(), json.size()}));
    if (!decoded)
      throw std::runtime_error("parse");
    return std::move(*decoded);
  };
  auto overrides = [&](const e::scene_description& scene) -> std::size_t {
    for (const auto& object : scene.objects)
      if (object.uuid == author.uuid)
        return object.prefab->overrides.size();
    throw std::runtime_error("missing prefab");
  };
  if (overrides(snapshot()) != 1 || prefab_history.undo().failed() || overrides(snapshot()) != 0 ||
      prefab_history.redo().failed() || overrides(snapshot()) != 1)
    return 42;
  ed::component_edit_target root_transform{.instance_uuid = author.uuid,
                                           .source_uuid = source->root_uuid,
                                           .component_type = e::math::transform::type_guid};
  auto child_transform = root_transform;
  child_transform.source_uuid = child.uuid;
  ed::editor_command_history root_history, child_history;
  ed::property_edit translation{
      .path = {gneiss::meta::resolve<gneiss::math::transform>(session.registry())
                   .capability<gneiss::meta::cap::object>()
                   .find_property("translation")
                   .id()},
      .data = e::value{e::math::vector3{5, 0, 0}}};
  if (ed::edit_component_description(session, root_history, world, root_transform, translation, 10)
          .failed() ||
      overrides(snapshot()) != 1 || root_history.undo().failed() || root_history.redo().failed())
    return 53;
  translation.data = e::value{e::math::vector3{3, 0, 0}};
  if (ed::edit_component_description(session, child_history, world, child_transform, translation,
                                     11)
          .failed())
    return 54;
  translation.data = e::value{e::math::vector3{6, 0, 0}};
  if (ed::edit_component_description(session, child_history, world, child_transform, translation,
                                     11)
          .failed() ||
      child_history.size() != 1 || overrides(snapshot()) != 2 ||
      session.select(session.find_node(ordinary_uuid)->node).failed() ||
      child_history.undo().failed() || overrides(snapshot()) != 1 ||
      child_history.redo().failed() || source->objects[1].transform.translation.x != 1)
    return 55;
  ed::property_edit bad_scale{
      .path = {gneiss::meta::resolve<gneiss::math::transform>(session.registry())
                   .capability<gneiss::meta::cap::object>()
                   .find_property("scale")
                   .id()},
      .data = e::value{e::math::vector3{0, 1, 1}}};
  if (ed::edit_component_description(session, child_history, world, child_transform, bad_scale,
                                     12) != e::error::invalid_argument ||
      child_history.size() != 1 || overrides(snapshot()) != 2)
    return 56;
  ed::property_edit restore{.path = {},
                            .object_type = e::runtime_type_of<e::math::transform>(),
                            .object = gneiss::make_ref<e::math::transform>(child.transform)};
  if (ed::edit_component_description(session, child_history, world, child_transform, restore, 0)
          .failed() ||
      overrides(snapshot()) != 1 || child_history.undo().failed() || overrides(snapshot()) != 2)
    return 57;
  auto saved = snapshot();
  // 保存后的描述重新准备和实例化，普通组件与 Prefab 差异均必须恢复。
  e::scene_content prepared;
  prepared.description =
      e::asset_ref<const e::scene_description>{std::make_shared<e::scene_description>(saved)};
  prepared.prefabs.emplace(
      author.prefab->uri,
      e::scene_prefab_dependency{.resource = {}, .description = e::prefab_asset_ref{source}});
  auto receipt = gneiss::test_support::scene_fixture::instantiate_scene(
      *session.scene_handle().owner(), std::move(prepared), {});
  if (!receipt)
    return 44;
  const auto loaded = receipt->instance;
  bool found_ordinary = false, found_prefab = false, found_child = false;
  for (const auto& address : receipt->objects) {
    auto node = world.object(address.entity);
    if (!node || !loaded.contains(*node))
      return 46;
    const auto transform = node->local_transform();
    if (address.object == author.uuid) {
      if (address.source == source->root_uuid)
        found_prefab = read(node->entity()).fov == 1.3F && transform.translation.x == 5;
      else if (address.source == child.uuid)
        found_child = transform.translation.x == 6;
    } else if (address.object == ordinary_uuid) {
      const auto camera = read(node->entity());
      found_ordinary =
          camera.near_plane == 200.0F && camera.far_plane == 400.0F && transform.translation.x == 6;
    }
  }
  loaded.unload();
  if (loaded.is_valid() || !found_ordinary || !found_prefab || !found_child)
    return 47;
  // 移除后不把旧历史应用到另一个节点。
  gneiss::editor::scene_subtree_snapshot removed_prefab;
  if (session.destroy_subtree(session.find_prefab_root(author.uuid)->node, removed_prefab)
          .failed() ||
      session.validate_selection().failed() || prefab_history.undo() != e::error::invalid_state)
    return 48;
  return 0;
}
}

int main() try {
  gneiss::install_fatal_handler();
  using namespace gneiss;
  using namespace gneiss::editor;
  std::shared_ptr<gneiss::app::application> app;
  gneiss::world_owner world_owner;
  gneiss::world* world_handle = nullptr;
  scene_edit_session session;
  editor_command_history history;
  entity_id first;
  entity_id second;
  auto registry = create_engine_registry();
  if (!registry)
    return 1;
  gneiss::app::configuration desc;
  if (gneiss::error{gneiss::test_support::assign_value(
                        gneiss::app::application::create(desc, *registry), app)}
          .failed() ||
      gneiss::test_support::assign_value(gneiss::create_native(*registry), world_owner).failed() ||
      (world_handle = world_owner.get()) == nullptr ||
      session.create_empty(*app, world_handle).failed() ||
      session.create_node("first", {}, first).failed() ||
      session.create_node("second", {}, second).failed() || session.select(first).failed()) {
    return 1;
  }
  const auto first_entity = session.query_node(first)->entity;
  const auto second_entity = session.query_node(second)->entity;
  const auto first_uuid = session.selected_node()->uuid;
  const auto is_x = [&](float expected) {
    const auto local = world_handle->find(session.find_node(first_uuid)->entity).local_transform();
    return std::abs(local.translation[0] - expected) < 0.0001F;
  };
  const auto edit_x = [&](float next, editor_command_history& target, std::uint64_t serial) {
    component_edit_target identity{.object_uuid = session.selected_node()->uuid,
                                   .component_type = gneiss::math::transform::type_guid};
    property_edit edit{.path = {gneiss::meta::resolve<gneiss::math::transform>(session.registry())
                                    .capability<gneiss::meta::cap::object>()
                                    .find_property("translation")
                                    .id()},
                       .data = gneiss::value{gneiss::math::vector3{next, 0, 0}}};
    return edit_component_description(session, target, *world_handle, identity, edit, serial);
  };
  // 同一次拖拽合并，新的交互形成独立历史；临时输入不被命令借用。
  if (edit_x(2.0F, history, 1U).failed() || edit_x(4.0F, history, 1U).failed() ||
      history.size() != 1U || !is_x(4.0F) || edit_x(6.0F, history, 2U).failed() ||
      history.size() != 2U || !is_x(6.0F)) {
    return 3;
  }
  // 选择改变后，撤销/重做必须仍定位原作者 UUID。
  if (session.select(second).failed() || history.undo().failed() || !is_x(4.0F) ||
      history.undo().failed() || !is_x(0.0F) || history.redo().failed() || !is_x(4.0F) ||
      history.redo().failed() || !is_x(6.0F)) {
    return 4;
  }
  if (session.find_node(first_uuid)->node != first ||
      session.query_node(first)->entity != first_entity ||
      session.query_node(second)->entity != second_entity)
    return 40;
  if (session.select(session.find_node(first_uuid)->node).failed()) {
    return 5;
  }
  editor_command_history no_capacity{0U};
  if (edit_x(8.0F, no_capacity, 3U) != gneiss::error::invalid_argument || !is_x(6.0F) ||
      no_capacity.can_undo()) {
    return 6;
  }
  component_edit_target identity{.object_uuid = session.selected_node()->uuid,
                                 .component_type = gneiss::math::transform::type_guid};
  property_edit invalid{.path = {gneiss::meta::resolve<gneiss::math::transform>(session.registry())
                                     .capability<gneiss::meta::cap::object>()
                                     .find_property("scale")
                                     .id()},
                        .data = gneiss::value{gneiss::math::vector3{0, 1, 1}}};
  if (edit_component_description(session, history, *world_handle, identity, invalid, 4) !=
          gneiss::error::invalid_argument ||
      history.size() != 2U) {
    return 8;
  }
  if (const auto status = camera_edits(session, session.find_node(first_uuid)->node); status != 0)
    return status;
  {
    editor_command_history hierarchy;
    const auto original_name = session.query_node(first)->display_name;
    session.clear_dirty();
    if (execute_scene_edit(
            hierarchy, session, "修改层级",
            [&] {
              auto status = session.rename_node(first, "renamed");
              return status.failed() ? status : session.reparent_node(first, second);
            },
            "hierarchy")
            .failed())
      return 141;
    if (hierarchy.undo().failed() || session.is_dirty() || session.query_node(first)->parent ||
        hierarchy.redo().failed() || !session.is_dirty() ||
        session.query_node(first)->parent != second ||
        session.query_node(first)->entity != first_entity ||
        session.query_node(second)->entity != second_entity || session.projection_status().failed())
      return 42;
    // 多步命令生成一次最终差异，合并必须覆盖全部修改。
    if (execute_scene_edit(
            hierarchy, session, "再次修改层级",
            [&] {
              auto status = session.rename_node(first, "renamed-again");
              return status.failed() ? status : session.reparent_node(first, {});
            },
            "hierarchy")
            .failed() ||
        hierarchy.size() != 1 || hierarchy.undo().failed() || session.query_node(first)->parent ||
        session.query_node(first)->display_name != original_name || hierarchy.redo().failed() ||
        session.query_node(first)->parent ||
        session.query_node(first)->display_name != "renamed-again" || hierarchy.undo().failed())
      return 142;
    if (session.is_dirty())
      return 43;
  }
  {
    editor_command_history rejected;
    const auto before = session.current_version();
    bool propagated = false;
    try {
      (void)execute_scene_edit(rejected, session, "模拟分配失败", [&]() -> gneiss::error {
        auto renamed = session.rename_node(first, "temporary");
        if (renamed.failed())
          return renamed;
        if (session.current_version() != before)
          return gneiss::error::internal;
        throw std::bad_alloc{};
      });
    } catch (const std::bad_alloc&) {
      propagated = true;
    }
    if (!propagated || rejected.size() != 0 || session.current_version() != before ||
        session.query_node(first)->entity != first_entity || session.projection_status().failed())
      return 143;
    if (execute_scene_edit(rejected, session, "失败后继续",
                           [&] { return session.rename_node(first, "recovered"); })
            .failed() ||
        rejected.undo().failed() || session.current_version() != before)
      return 144;
  }
  {
    editor_command_history structure;
    entity_id inserted;
    if (execute_scene_edit(structure, session, "添加对象", [&] {
          return session.create_node("inserted", {}, inserted);
        }).failed())
      return 44;
    const auto inserted_uuid = session.query_node(inserted)->uuid;
    if (structure.undo().failed() || session.find_node(inserted_uuid) ||
        session.query_node(second)->entity != second_entity || structure.redo().failed() ||
        !session.find_node(inserted_uuid) || session.projection_status().failed())
      return 45;
    if (structure.undo().failed())
      return 46;
    structure.clear();
    scene_subtree_snapshot subtree;
    if (execute_scene_edit(structure, session, "删除对象", [&] {
          return session.destroy_subtree(first, subtree);
        }).failed())
      return 47;
    if (structure.undo().failed() || session.projection_status().failed() ||
        !session.find_node(first_uuid) || session.find_node(first_uuid)->entity == first_entity ||
        session.query_node(second)->entity != second_entity)
      return 48;
    if (structure.redo().failed() || session.find_node(first_uuid) || structure.undo().failed() ||
        session.query_node(second)->entity != second_entity || session.projection_status().failed())
      return 49;
  }
  scene_subtree_snapshot removed;
  if (session.destroy_subtree(session.find_node(first_uuid)->node, removed).failed() ||
      history.undo() != gneiss::error::invalid_state || !history.can_undo()) {
    return 9;
  }
  history.clear();
  session.close();
  return 0;
} catch (...) {
  return 10;
}
