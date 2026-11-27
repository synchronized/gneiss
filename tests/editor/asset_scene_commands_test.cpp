// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../support/document_prefab.hpp"
#include "../support/engine_registry.hpp"
#include "../support/scene_query.hpp"
#include "../support/value_result.hpp"
#include "documents/commands/editor_asset_edit.hpp"
#include "documents/commands/editor_prefab_edit.hpp"
#include "documents/editor_scene_loader.hpp"
#include <chrono>
#include <cstdio>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/base/rid.hpp>
#include <gneiss/engine/core/tasks/scheduler.hpp>
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/scene/component_registration.hpp>
#include <gneiss/engine/function/scene/world.hpp>
#include <thread>

#include <gneiss/engine/core/math/transform.hpp>

#include <stdexcept>
#include <string>

int main() try {
  using namespace gneiss;
  using namespace gneiss::editor;
  const std::string assets = GNEISS_EDITOR_TEST_ASSET_ROOT;
  gneiss::app::configuration desc;
  desc.asset_root = assets;
  gneiss::tasks::scheduler scheduler({.mode = gneiss::tasks::execution_mode::cooperative});
  desc.executor = &scheduler;
  std::shared_ptr<gneiss::app::application> app;
  gneiss::world_owner world_owner;
  gneiss::world* world = nullptr;
  document_editing editing;
  auto& session = editing.document();
  auto& history = editing.history();
  editor_camera camera;
  editor_scene_loader loader;
  if (gneiss::error{
          gneiss::test_support::assign_value(
              gneiss::app::application::create(desc, gneiss::test_support::make_engine_registry()),
              app)}
          .failed() ||
      gneiss::test_support::assign_value(gneiss::create_native(app->registry()), world_owner)
          .failed() ||
      (world = world_owner.get()) == nullptr || camera.initialize().failed() || !app->step() ||
      loader.request(*app, editing, "asset://scenes/triangle.scene.json").failed()) {
    return 1;
  }
  const auto wait = [&](auto pending, auto advance) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (pending()) {
      if (std::chrono::steady_clock::now() >= deadline)
        throw std::runtime_error("异步编辑超时");
      (void)scheduler.run_ready();
      (void)app->step();
      advance();
      std::this_thread::yield();
    }
  };
  wait([&] { return loader.active() || loader.visual_loading(); },
       [&] {
         bool changed{};
         if (loader.advance(*app, editing, *world, camera, changed).failed())
           throw std::runtime_error("场景加载失败");
       });
  if (loader.operation().failed())
    return 1;
  const auto add_mesh_asset = [&](scene_edit_session& document, editor_command_history& commands,
                                  std::string_view name, mesh_asset_reference refs) {
    editor_asset_edit operation;
    auto status = operation.request_add(*app, document, commands, name, refs);
    if (status.failed())
      return status;
    wait([&] { return operation.active(); }, [&] { operation.advance(*app, document, commands); });
    return operation.operation();
  };
  const auto replace_mesh_assets = [&](scene_edit_session& document,
                                       editor_command_history& commands, gneiss::guid uuid,
                                       mesh_asset_reference refs) {
    editor_asset_edit operation;
    auto status = operation.request(*app, document, commands, uuid, refs);
    if (status.failed())
      return status;
    wait([&] { return operation.active(); }, [&] { operation.advance(*app, document, commands); });
    return operation.operation();
  };
  const auto add_prefab_asset = [&](scene_edit_session& document, editor_command_history& commands,
                                    std::string_view name, std::string_view uri, entity_id parent) {
    editor_prefab_edit operation;
    auto status = operation.request(*app, scheduler, document, commands, name, uri, parent);
    if (status.failed())
      return status;
    wait([&] { return operation.active(); }, [&] { operation.advance(); });
    return operation.operation();
  };
  const auto run_history = [&](bool undo) {
    auto status = undo ? history.undo() : history.redo();
    wait([&] { return history.is_pending(); }, [&] { status = history.advance_pending(); });
    return status;
  };
  const auto initial_count = gneiss::test_support::scene_query(session).nodes.size();
  const auto parent_uuid = gneiss::test_support::scene_query(session).nodes.front().uuid;
  constexpr auto mesh = "asset://models/triangle.mesh.json";
  constexpr auto material = "asset://materials/triangle.material.json";
  constexpr auto prefab = "asset://prefabs/test.prefab.json";
  const auto add_temporary_mesh = [&] {
    const std::string name = "Mesh";
    const std::string mesh_uri = mesh;
    const std::string material_uri = material;
    return add_mesh_asset(session, history, name,
                          {.mesh_uri = mesh_uri, .material_uri = material_uri});
  };
  if (add_temporary_mesh().failed() ||
      gneiss::test_support::scene_query(session).nodes.size() != initial_count + 1U ||
      !session.is_dirty() || history.size() != 1U) {
    return 2;
  }
  const auto uuid = session.selected_node()->uuid;
  const auto component_type = gneiss::mesh_component_description::type_guid;
  const auto component_uuid = session.selected_node()->components.identity(component_type);
  const auto projected_identity = [&] {
    auto object = session.find_node(uuid);
    if (!object)
      return gneiss::guid{};
    auto components = gneiss::capture_components(*world, object->node);
    return components ? components->identity(component_type) : gneiss::guid{};
  };
  if (!component_uuid || projected_identity() != component_uuid)
    return 81;
  if (session.select(session.find_node(parent_uuid)->node).failed() || run_history(true).failed() ||
      session.find_node(uuid).ok() || run_history(false).failed() ||
      session.find_node(uuid).failed() || session.find_node(uuid)->display_name != "Mesh") {
    return 3;
  }
  if (projected_identity() != component_uuid)
    return 82;
  if (replace_mesh_assets(
          session, history, uuid,
          {.mesh_uri = mesh, .material_uri = "asset://materials/missing.material.json"})
          .ok() ||
      history.size() != 1U ||
      session.find_node(uuid)->components.get<gneiss::mesh_component_description>()->material_uri !=
          material ||
      replace_mesh_assets(
          session, history, *gneiss::guid::parse("ffffffff-ffff-4fff-8fff-ffffffffffff"),
          {.mesh_uri = mesh, .material_uri = material}) != gneiss::error::not_found) {
    return 4;
  }
  if (replace_mesh_assets(session, history, uuid, {.mesh_uri = mesh, .material_uri = material})
          .failed() ||
      history.size() != 1U || run_history(true).failed() || run_history(false).failed()) {
    return 5;
  }
  const auto add_temporary_prefab = [&] {
    const std::string name = "Prefab";
    const std::string uri = prefab;
    return add_prefab_asset(session, history, name, uri, session.find_node(parent_uuid)->node);
  };
  if (add_temporary_prefab().failed() || session.selected_prefab_node().failed()) {
    return 6;
  }
  const auto prefab_uuid = session.selected_prefab_node()->instance_uuid;
  if (run_history(true).failed() || session.find_prefab_root(prefab_uuid).ok() ||
      run_history(false).failed() || session.find_prefab_root(prefab_uuid).failed() ||
      session.find_prefab_root(prefab_uuid)->parent != session.find_node(parent_uuid)->node) {
    return 7;
  }
  // 容量耗尽时撤回刚创建的节点/实例，且不能把干净文档标脏。
  editor_command_history full{0U};
  session.clear_dirty();
  const auto nodes = gneiss::test_support::scene_query(session).nodes.size();
  const auto prefabs = gneiss::test_support::scene_query(session).prefab_nodes.size();
  const auto mesh_failed =
      add_mesh_asset(session, full, "Rollback Mesh", {.mesh_uri = mesh, .material_uri = material});
  if (mesh_failed != gneiss::error::invalid_argument ||
      gneiss::test_support::scene_query(session).nodes.size() != nodes || session.is_dirty()) {
    std::fprintf(stderr, "网格回滚：结果=%d 节点=%zu/%zu 脏状态=%d\n", mesh_failed.code(),
                 gneiss::test_support::scene_query(session).nodes.size(), nodes,
                 session.is_dirty());
    return 8;
  }
  const auto prefab_failed = add_prefab_asset(session, full, "Rollback Prefab", prefab,
                                              session.find_node(parent_uuid)->node);
  if (prefab_failed != gneiss::error::invalid_argument ||
      gneiss::test_support::scene_query(session).prefab_nodes.size() != prefabs ||
      session.is_dirty() || full.can_undo()) {
    std::fprintf(stderr, "Prefab 回滚：结果=%d 节点=%zu/%zu 脏状态=%d\n", prefab_failed.code(),
                 gneiss::test_support::scene_query(session).prefab_nodes.size(), prefabs,
                 session.is_dirty());
    return 8;
  }
  // 相同资源是无操作，不消耗历史容量，也不把文档标脏。
  if (replace_mesh_assets(session, full, uuid, {.mesh_uri = mesh, .material_uri = material}) !=
          gneiss::error::success ||
      session.is_dirty() ||
      session.find_node(uuid)->components.get<gneiss::mesh_component_description>()->material_uri !=
          material) {
    return 9;
  }
  editor_asset_edit removal;
  editor::scene_mesh_binding removed_binding, restored_binding;
  if (gneiss::test_support::take_value(session.capture_mesh_binding(session.find_node(uuid)->node),
                                       removed_binding)
          .failed() ||
      removal.request_remove(session, history, uuid).failed() ||
      session.find_node(uuid)->components.get<gneiss::mesh_component_description>() != nullptr ||
      run_history(true).failed() ||
      gneiss::test_support::take_value(session.capture_mesh_binding(session.find_node(uuid)->node),
                                       restored_binding)
          .failed() ||
      session.find_node(uuid)->components.get<gneiss::mesh_component_description>() == nullptr ||
      removed_binding.mesh != restored_binding.mesh ||
      removed_binding.material != restored_binding.material || run_history(false).failed() ||
      run_history(true).failed())
    return 12;
  history.clear();
  editor::scene_mesh_binding before, after;
  scene_subtree_snapshot snapshot;
  entity_id restored;
  if (gneiss::test_support::take_value(session.capture_mesh_binding(session.find_node(uuid)->node),
                                       before)
          .failed() ||
      session.destroy_subtree(session.find_node(uuid)->node, snapshot).failed() ||
      snapshot.resources.size() != 1U || session.restore_subtree(snapshot, restored).failed() ||
      gneiss::test_support::take_value(session.capture_mesh_binding(restored), after).failed() ||
      before.mesh != after.mesh || before.material != after.material)
    return 11;
  // Prefab 来源网格移除保留实际资源；历史清空后恢复来源走异步准备。
  auto mesh_prefab = std::make_shared<gneiss::prefab_description>();
  mesh_prefab->uuid = gneiss::guid::from_bytes({88, 1});
  mesh_prefab->root_uuid = gneiss::guid::from_bytes({88, 2});
  gneiss::game_object_description mesh_root;
  mesh_root.uuid = mesh_prefab->root_uuid;
  mesh_root.components.set(gneiss::mesh_component_description{mesh, material});
  mesh_prefab->objects.push_back(mesh_root);
  gneiss::game_object_description mesh_instance;
  mesh_instance.uuid = gneiss::guid::from_bytes({88, 3});
  mesh_instance.prefab.emplace();
  mesh_instance.prefab->uri = "asset://prefabs/memory.prefab.json";
  entity_id mesh_node;
  const std::array mesh_bindings{before};
  if (gneiss::test_support::take_value(
          gneiss::test_support::place_document_prefab(
              session, mesh_instance, gneiss::prefab_asset_ref{mesh_prefab}, mesh_bindings, false),
          mesh_node)
          .failed() ||
      session.validate_selection().failed())
    return 20;
  component_edit_target mesh_target{.instance_uuid = mesh_instance.uuid,
                                    .source_uuid = mesh_root.uuid,
                                    .component_type =
                                        gneiss::mesh_component_description::type_guid};
  if (edit_prefab_component_structure(session, history, mesh_target,
                                      prefab_component_action::remove)
          .failed() ||
      history.undo().failed())
    return 21;
  editor::scene_mesh_binding restored_source;
  if (gneiss::test_support::take_value(
          session.capture_mesh_binding(session.find_prefab_root(mesh_instance.uuid)->node),
          restored_source)
          .failed() ||
      restored_source.mesh != before.mesh || restored_source.material != before.material)
    return 22;
  if (history.redo().failed() || history.clear().failed())
    return 23;
  editor_asset_edit restore_source;
  if (restore_source.request_restore_source(*app, session, history, mesh_target).failed())
    return 24;
  wait([&] { return restore_source.active(); },
       [&] { restore_source.advance(*app, session, history); });
  // 文档恢复会重建实例；历史重放后必须按作者身份重新取节点句柄。
  const auto restored_node = [&] {
    const auto node =
        session.find_prefab_source(mesh_target.instance_uuid, mesh_target.source_uuid);
    return node ? node->node : entity_id{};
  };
  if (restore_source.operation().failed())
    return 25;
  auto restored_state =
      session.capture_component_override(restored_node(), mesh_target.component_type);
  auto restored_components = session.components(restored_node());
  if (!restored_state || !restored_components || restored_state->removed ||
      !restored_components->find(mesh_target.component_type))
    return 25;
  if (history.undo().failed())
    return 26;
  restored_components = session.components(restored_node());
  if (!restored_components || restored_components->find(mesh_target.component_type) ||
      history.redo().failed())
    return 26;
  history.clear();
  session.close();
  return 0;
} catch (...) {
  return 10;
}
