// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "../support/async_document.hpp"
#include "../support/engine_registry.hpp"
#include "../support/scene_query.hpp"
#include "../support/value_result.hpp"
#include "documents/commands/editor_asset_edit.hpp"
#include "documents/scene_document_snapshot.hpp"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/rid.hpp>
#include <gneiss/engine/core/math/transform.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/core/tasks/scheduler.hpp>
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/asset/asset_manager.hpp>
#include <gneiss/engine/function/scene/world.hpp>
#include <gneiss/engine/resource/asset_file.hpp>
#include <source_location>
#include <stdexcept>
#include <thread>

namespace {
using namespace gneiss;
void check(bool value, std::source_location location = std::source_location::current()) {
  if (!value) {
    throw std::runtime_error("资产编辑验证失败：" + std::to_string(location.line()));
  }
}
struct fixture {
  std::filesystem::path root =
      std::filesystem::temp_directory_path() /
      ("gneiss-edit-" +
       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  fixture() {
    std::filesystem::create_directories(root);
    std::ofstream(root / "mesh.json")
        << R"({"format":"gneiss.mesh","version":3,"topology":"triangle_list","vertices":[[0,0,0],[1,0,0],[0,1,0]],"uvs":[[0,0],[0,0],[0,0]],"normals":[[0.0,0.0,1.0],[0.0,0.0,1.0],[0.0,0.0,1.0]]})";
    std::ofstream(root / "a.json")
        << R"({"format":"gneiss.material","version":6,"parameters":{"metallic":0,"roughness":1,"color":[1,0,0,1]},"texture_uris":["","","","",""]})";
    std::ofstream(root / "b.json")
        << R"({"format":"gneiss.material","version":6,"parameters":{"metallic":0,"roughness":1,"color":[0,1,0,1]},"texture_uris":["","","","",""]})";
    std::ofstream(root / "scene.json")
        << R"({"format":"gneiss.scene","version":5,"scene_uuid":"00000000-0000-4000-8000-000000000001","objects":[{"uuid":"00000000-0000-4000-8000-000000000002","parent":{"object":null,"source":null},"transform":{"translation":[0,0,0],"rotation":[0,0,0,1],"scale":[1,1,1]},"components":[{"$type_guid":"11a0217a-2eab-4f61-8011-4a63a26e0102","$content":{"mesh":"asset://mesh.json","material":"asset://a.json","uuid":"5d6259bd-68fa-4f9c-b079-c8dc79041fdc"}}]}]})";
  }
  ~fixture() {
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
  }
};
void run(gneiss::tasks::execution_mode mode) {
  fixture files;
  gneiss::tasks::scheduler scheduler({.workers = 1U, .mode = mode});
  std::shared_ptr<gneiss::app::application> app;
  gneiss::app::configuration desc;
  const auto root = files.root.string();
  desc.asset_root = root;
  desc.executor = &scheduler;
  check(gneiss::error{gneiss::test_support::assign_value(
            gneiss::app::application::create(desc, gneiss::test_support::make_engine_registry()),
            app)} == gneiss::error::success);

  auto created_world = gneiss::create_native(app->registry());
  check(bool(created_world));
  auto world_owner = std::move(*created_world);
  auto* world = world_owner.get();
  editor::scene_edit_session session;
  editor::editor_command_history history;
  editor::editor_asset_edit edit;
  check(gneiss::test_support::open_document(session, *app, world, "asset://scene.json",
                                            &scheduler) == gneiss::error::success);
  const auto uuid = gneiss::test_support::scene_query(session).nodes.front().uuid;
  const auto drive = [&] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (edit.active()) {
      if (mode == gneiss::tasks::execution_mode::cooperative) {
        (void)scheduler.run_ready();
      }
      check(app->step().ok());
      edit.advance(*app, session, history);
      check(std::chrono::steady_clock::now() < deadline);
      std::this_thread::yield();
    }
  };
  const auto request = [&](std::string_view material) {
    return edit.request_property(
        *app, session, history,
        {.object_uuid = uuid, .component_type = gneiss::mesh_component_description::type_guid},
        {.path = {gneiss::property_id{2}}, .data = gneiss::value{std::string(material)}});
  };
  const auto binding = [&] {
    gneiss::editor::scene_mesh_binding value;
    check(gneiss::test_support::take_value(
              session.capture_mesh_binding(session.find_node(uuid)->node), value) ==
          gneiss::error::success);
    return value;
  };
  const auto initial_binding = binding();
  check(request("asset://b.json") == gneiss::error::success && edit.active() && edit.visible());
  check(history.size() == 0U && gneiss::test_support::scene_query(session)
                                        .nodes.front()
                                        .components.get<gneiss::mesh_component_description>()
                                        ->material_uri == "asset://a.json");
  check(request("asset://b.json") == gneiss::error::not_ready);
  drive();
  check(edit.operation() == gneiss::error::success && !edit.visible() && history.size() == 1U);
  check(gneiss::test_support::scene_query(session)
            .nodes.front()
            .components.get<gneiss::mesh_component_description>()
            ->material_uri == "asset://b.json");
  const auto changed_binding = binding();
  check(initial_binding.material != changed_binding.material);
  // 过期 expected 必须拒绝，资源与文档状态均不改变。
  const auto was_dirty = session.is_dirty();
  session.clear_dirty();
  const auto target_node = session.find_node(uuid)->node;
  check(session.replace_mesh_binding(target_node, initial_binding, initial_binding) ==
        gneiss::error::invalid_state);
  check(binding().material == changed_binding.material && !session.is_dirty());
  auto foreign = gneiss::error{gneiss::error::success};
  std::thread worker([&] {
    foreign = session.replace_mesh_binding(target_node, changed_binding, initial_binding);
  });
  worker.join();
  check(foreign == gneiss::error::invalid_state && binding().material == changed_binding.material &&
        !session.is_dirty());
  if (was_dirty)
    session.mark_dirty();
  std::ofstream(files.root / "a.json") << "broken";
  std::ofstream(files.root / "b.json") << "broken";
  check(history.undo() == gneiss::error::success &&
        gneiss::test_support::scene_query(session)
                .nodes.front()
                .components.get<gneiss::mesh_component_description>()
                ->material_uri == "asset://a.json");
  check(binding().material == initial_binding.material);
  check(history.redo() == gneiss::error::success &&
        gneiss::test_support::scene_query(session)
                .nodes.front()
                .components.get<gneiss::mesh_component_description>()
                ->material_uri == "asset://b.json");
  check(binding().material == changed_binding.material);
  // 新材质准备期间撤销前一次编辑；迟到结果不得覆盖撤销后的确切版本。
  std::ofstream(files.root / "c.json")
      << R"({"format":"gneiss.material","version":6,"parameters":{"metallic":0,"roughness":1,"color":[0,0,1,1]},"texture_uris":["","","","",""]})";
  check(request("asset://c.json") == gneiss::error::success && edit.active());
  check(history.undo() == gneiss::error::success);
  drive();
  check(edit.operation() == gneiss::error::invalid_state && history.size() == 1U &&
        binding().material == initial_binding.material);
  check(history.redo() == gneiss::error::success && binding().material == changed_binding.material);
  edit.dismiss();
  check(history.undo() == gneiss::error::success);
  check(request("asset://b.json") == gneiss::error::success && !edit.active() && !edit.visible());
  const auto count = history.size();
  check(request("asset://missing.json") == gneiss::error::success);
  drive();
  check(edit.operation().failed() && history.size() == count &&
        gneiss::test_support::scene_query(session)
                .nodes.front()
                .components.get<gneiss::mesh_component_description>()
                ->material_uri == "asset://b.json");
  edit.dismiss();
  check(request("asset://missing.json") == gneiss::error::success);
  edit.cancel(*app);
  check(!edit.active() && edit.operation() == gneiss::error::cancelled);
  check(request("asset://missing.json").ok());
  // 原编号失效后，旧操作不能领取新请求的回执，也不能取消新请求。
  edit.cancel(*app);
  const gneiss::render_resource_source replacement{"asset://other-missing.json",
                                                   gneiss::render_resource_kind::material};
  auto other = app->assets().load_batch({&replacement, 1});
  check(other && bool(*other));
  edit.cancel(*app);
  check(bool(*other)); // 重复取消旧命令不能取消新请求。
  other->reset();
  edit.dismiss();
  check(!edit.visible() && history.size() == count);
  // 创建同样先准备，成功才产生节点；命令持有资源引用，坏文件不影响当前成功内容的复用。
  const editor::mesh_asset_reference new_assets{.mesh_uri = "asset://mesh.json",
                                                .material_uri = "asset://b.json"};
  check(edit.request_add(*app, session, history, "new node", new_assets) == gneiss::error::success);
  check(!edit.active() && gneiss::test_support::scene_query(session).nodes.size() == 2U &&
        history.size() == count + 1U);
  drive();
  check(edit.operation() == gneiss::error::success &&
        gneiss::test_support::scene_query(session).nodes.size() == 2U);
  const auto created_uuid = gneiss::test_support::scene_query(session).nodes.back().uuid;
  // 直接文档入口拒绝重复身份和不匹配资源，失败不改变场景、选择或脏状态。
  const auto selected = session.selection();
  auto prepared = session.capture_mesh_binding(selected);
  check(bool(prepared));
  editor::mesh_node_creation creation{.uuid = created_uuid,
                                      .parent = {},
                                      .display_name = "duplicate",
                                      .mesh_uri = std::string(new_assets.mesh_uri),
                                      .material_uri = std::string(new_assets.material_uri)};
  session.clear_dirty();
  auto duplicate = session.create_mesh_node(creation, *prepared);
  check(!duplicate && duplicate.error() == gneiss::error::invalid_argument);
  check(editor::make_editor_uuid(creation.uuid).ok());
  auto invalid_resources = session.create_mesh_node(creation, {});
  check(!invalid_resources && invalid_resources.error() == gneiss::error::invalid_argument);
  check(gneiss::test_support::scene_query(session).nodes.size() == 2U &&
        session.selection() == selected && !session.is_dirty());
  check(bool(!session.find_node(creation.uuid)));
  check(session.scene_handle().size() == 2U);
  std::ofstream(files.root / "mesh.json") << "broken";
  check(history.undo() == gneiss::error::success && session.find_node(created_uuid).failed());
  check(history.redo() == gneiss::error::success && session.find_node(created_uuid).ok());
  editor::editor_command_history disabled{0U};
  check(edit.request_add(*app, session, disabled, "rejected", new_assets) ==
        gneiss::error::invalid_argument);
  check(!edit.active() && gneiss::test_support::scene_query(session).nodes.size() == 2U);
  check(edit.request_add(*app, session, history, "ready node", new_assets) ==
        gneiss::error::success);
  check(!edit.active() && !edit.visible() &&
        gneiss::test_support::scene_query(session).nodes.size() == 3U);
  const auto creation_count = history.size();
  check(edit.request_add(*app, session, history, "missing",
                         {.mesh_uri = "asset://mesh.json",
                          .material_uri = "asset://missing.json"}) == gneiss::error::success);
  drive();
  check(edit.operation().failed() &&
        gneiss::test_support::scene_query(session).nodes.size() == 3U &&
        history.size() == creation_count);
  edit.dismiss();
  // 文档已经关闭的迟到成功回执不能提交历史或修改已关闭文档。
  std::ofstream(files.root / "c.json")
      << R"({"format":"gneiss.material","version":6,"parameters":{"metallic":0,"roughness":1,"color":[0,0,1,1]},"texture_uris":["","","","",""]})";
  check(request("asset://c.json") == gneiss::error::success);
  session.close();
  drive();
  check(edit.operation() == gneiss::error::invalid_state && history.size() == creation_count);
  // 取消编辑只放弃回执；主循环已提交的共享资产加载可以继续，不要求回滚缓存。
  history.clear();
  // 旧请求还在准备时切换到另一个有效场景；不能将旧编辑结果应用到新场景。
  check(session.create_empty(*app, world) == gneiss::error::success);
  std::ofstream(files.root / "d.json")
      << R"({"format":"gneiss.material","version":6,"parameters":{"metallic":0,"roughness":1,"color":[1,1,0,1]},"texture_uris":["","","","",""]})";
  check(edit.request_add(*app, session, history, "stale",
                         {.mesh_uri = "asset://mesh.json", .material_uri = "asset://d.json"}) ==
        gneiss::error::success);
  check(edit.active());
  const auto previous_scene = session.scene_handle();
  check(session.create_empty(*app, world) == gneiss::error::success);
  const auto new_scene = session.scene_handle();
  check(new_scene != previous_scene);
  drive();
  check(edit.operation() == gneiss::error::invalid_state && session.scene_handle() == new_scene &&
        gneiss::test_support::scene_query(session).nodes.empty() && history.size() == 0U);
  // 文档入口负责应用停止和关闭边界，Scene 不依赖 Application。
  check(edit.request_add(*app, session, history, "stopping",
                         {.mesh_uri = "asset://mesh.json", .material_uri = "asset://d.json"})
            .ok());
  check(edit.active());
  app->request_exit();
  auto stopping = app->step();
  check(stopping && *stopping == gneiss::app::lifecycle::stopping);
  edit.advance(*app, session, history);
  check(!edit.active() && edit.operation() == gneiss::error::invalid_state);
  check(session.replace_mesh_binding({}, {}, {}) == gneiss::error::invalid_state);
  auto stopped_create = session.create_mesh_node({}, {});
  auto stopped_capture = session.capture_mesh_binding({});
  check(!stopped_create && stopped_create.error() == gneiss::error::invalid_state);
  check(!stopped_capture && stopped_capture.error() == gneiss::error::invalid_state);
  session.close();
  check(session.replace_mesh_binding({}, {}, {}) == gneiss::error::invalid_state);
  auto closed_create = session.create_mesh_node({}, {});
  auto closed_capture = session.capture_mesh_binding({});
  check(!closed_create && closed_create.error() == gneiss::error::invalid_state);
  check(!closed_capture && closed_capture.error() == gneiss::error::invalid_state);
}
void prefab_edits(gneiss::tasks::execution_mode mode) {
  namespace e = gneiss;
  fixture files;
  gneiss::tasks::scheduler scheduler({.workers = 1U, .mode = mode});
  std::shared_ptr<app::application> app;
  app::configuration config;
  const auto root_path = files.root.string();
  config.asset_root = root_path;
  config.executor = &scheduler;
  check(gneiss::test_support::assign_value(
            app::application::create(config, gneiss::test_support::make_engine_registry()), app)
            .ok());

  const auto uuid = [](unsigned n) {
    e::guid::byte_array bytes{};
    bytes[15] = static_cast<std::uint8_t>(n);
    return e::guid{bytes};
  };
  const auto write = [&](const char* name, const auto& value) {
    auto encoded = gneiss::asset_file::serialize_bytes(
        e::serialization::write_context{app->registry()}, value);
    check(bool(encoded));
    std::ofstream file(files.root / name, std::ios::binary);
    file.write(reinterpret_cast<const char*>(encoded->data()),
               static_cast<std::streamsize>(encoded->size()));
  };
  e::prefab_description prefab;
  prefab.uuid = uuid(1);
  prefab.root_uuid = uuid(2);
  e::game_object_description source;
  source.uuid = prefab.root_uuid;
  source.name = "root";
  source.components.set(e::mesh_component_description{"asset://mesh.json", "asset://a.json"});
  prefab.objects.push_back(source);
  source.uuid = uuid(3);
  source.parent.object = prefab.root_uuid;
  source.name = "child";
  prefab.objects.push_back(source);
  write("prefab.json", prefab);
  e::scene_description scene;
  scene.uuid = uuid(4);
  e::game_object_description author;
  author.uuid = uuid(5);
  author.name = "first";
  author.prefab.emplace();
  author.prefab->uri = "asset://prefab.json";
  scene.objects.push_back(author);
  author.uuid = uuid(6);
  author.name = "second";
  scene.objects.push_back(author);
  write("prefab-scene.json", scene);
  auto created_world = gneiss::create_native(app->registry());
  check(bool(created_world));
  auto world_owner = std::move(*created_world);
  auto* world = world_owner.get();
  editor::scene_edit_session document;
  editor::editor_command_history history;
  editor::editor_asset_edit edit;
  check(test_support::open_document(document, *app, world, "asset://prefab-scene.json", &scheduler)
            .ok());
  const editor::component_edit_target child{.instance_uuid = uuid(5),
                                            .source_uuid = uuid(3),
                                            .component_type =
                                                e::mesh_component_description::type_guid};
  auto root = child;
  root.source_uuid = prefab.root_uuid;
  const auto binding = [&](const editor::component_edit_target& target) {
    gneiss::editor::scene_mesh_binding result;
    const auto node = document.find_prefab_source(target.instance_uuid, target.source_uuid);
    check(bool(node));
    check(gneiss::test_support::take_value(document.capture_mesh_binding(node->node), result).ok());
    return result;
  };
  const auto drive = [&] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (edit.active()) {
      if (mode == gneiss::tasks::execution_mode::cooperative)
        (void)scheduler.run_ready();
      check(app->step().ok());
      edit.advance(*app, document, history);
      check(std::chrono::steady_clock::now() < deadline);
      std::this_thread::yield();
    }
  };
  const auto request = [&](const auto& target, std::string uri) {
    return edit.request_property(*app, document, history, target,
                                 {.path = {e::property_id{2}}, .data = e::value{uri}});
  };
  const auto capture = [&] {
    auto bytes = document.serialize();
    check(bytes.has_value());
    auto current = e::asset_file::deserialize<e::scene_description>(
        e::serialization::read_context{app->registry()},
        std::as_bytes(std::span{bytes->data(), bytes->size()}));
    check(current.has_value());
    return *current;
  };
  const auto overrides = [&] {
    const auto current = capture();
    const auto found =
        std::ranges::find(current.objects, uuid(5), &e::game_object_description::uuid);
    check(found != current.objects.end() && found->prefab.has_value());
    return found->prefab->overrides.size();
  };
  const auto before = binding(child);
  check(request(child, "").ok() && !edit.active() && !binding(child).material);
  check(history.undo().ok() && binding(child).material == before.material);
  check(history.redo().ok() && !binding(child).material);
  check(history.undo().ok() && binding(child).material == before.material);
  history.clear();
  check(request(child, "asset://b.json").ok() && edit.active());
  check(binding(child).material == before.material && history.size() == 0);
  drive();
  check(edit.operation().ok() && history.size() == 1);
  const auto changed = binding(child);
  check(changed.material != before.material);
  check(overrides() == 1);
  auto second = child;
  second.instance_uuid = uuid(6);
  check(binding(second).material == before.material);
  check(document.select(document.find_prefab_source(second.instance_uuid, second.source_uuid)->node)
            .ok());
  check(history.undo().ok() && binding(child).material == before.material);
  check(overrides() == 0);
  check(history.redo().ok() && binding(child).material == changed.material);
  check(request(root, "asset://b.json").ok() && !edit.active());
  check(overrides() == 2);
  const auto count = history.size();
  check(request(root, "asset://b.json").ok() && history.size() == count);
  check(request(child, "asset://missing.json").ok());
  drive();
  check(edit.operation().failed() && history.size() == count &&
        binding(child).material == changed.material);
  edit.dismiss();
  std::shared_ptr<gneiss::editor::scene_subtree_snapshot> captured;
  auto captured_document = document.capture_subtree(document.find_prefab_root(uuid(5))->node);
  check(captured_document.has_value());
  captured =
      std::make_shared<gneiss::editor::scene_subtree_snapshot>(std::move(*captured_document));
  const auto captured_author = captured->description()->objects.front();
  auto source_snapshot = captured->resources.at(uuid(5)).prefab_source(app->registry());
  check(source_snapshot.has_value());
  const auto captured_source = *source_snapshot;
  check(captured_source->objects[1].components.get<e::mesh_component_description>()->material_uri ==
        "asset://a.json");
  // 来源刷新快照必须持有覆盖资源，撤销/重做不依赖文件或弱缓存。
  editor::prefab_header_snapshot frozen_source{captured_author, captured_source,
                                               captured->resources.at(uuid(5)).source_asset};
  // 冻结前发生独立来源重载，仍必须采用捕获时的固定描述。
  auto reloading = app->assets().reload<e::prefab>("asset://prefab.json");
  check(bool(reloading));
  const auto reload_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (reloading->status() == e::error::not_ready) {
    if (mode == gneiss::tasks::execution_mode::cooperative)
      (void)scheduler.run_ready();
    (void)app->step();
    check(std::chrono::steady_clock::now() < reload_deadline);
    std::this_thread::yield();
  }
  auto reloaded = reloading->take();
  check(bool(reloaded) && (*reloaded)->snapshot() != captured_source);
  check(frozen_source.source_asset == *reloaded);
  auto frozen = editor::freeze_prefab_snapshot(app->registry(), frozen_source,
                                               document.current_version().content().assets);
  check(frozen.has_value());
  check(frozen->resources.at(uuid(5)).prefab_content ==
        captured->resources.at(uuid(5)).prefab_content);
  check(frozen->resources.at(uuid(5)).source_asset == frozen_source.source_asset);
  check(frozen->resources.at(uuid(5)).source_nodes[1].material == changed.material);
  // 冻结是只读操作，不创建文档版本或绕过历史；随后撤销仍命中原编辑命令。
  check(document.validate_selection().ok());
  check(binding(child).material == changed.material);
  check(history.undo().ok() && binding(root).material == before.material);
  check(history.redo().ok() && binding(root).material == changed.material);
  // 网格 URI 与材质 URI 走同一属性请求，加载完成前继续使用原网格。
  std::filesystem::copy_file(files.root / "mesh.json", files.root / "mesh2.json");
  check(edit.request_property(
                *app, document, history, child,
                {.path = {e::property_id{1}}, .data = e::value{std::string("asset://mesh2.json")}})
            .ok());
  check(edit.active() && binding(child).mesh == before.mesh);
  drive();
  check(edit.operation().ok() && e::resource_uri(binding(child).mesh) == "asset://mesh2.json");
  // 文件保存后通过实际异步场景加载链重建；两实例的差异必须保留。
  write("saved.json", capture());
  std::shared_ptr<app::application> reopened_app;
  check(gneiss::test_support::assign_value(
            app::application::create(config, gneiss::test_support::make_engine_registry()),
            reopened_app)
            .ok());

  auto reopened_world = gneiss::create_native(reopened_app->registry());
  check(bool(reopened_world));
  editor::scene_edit_session reopened;
  check(test_support::open_document(reopened, *reopened_app, reopened_world->get(),
                                    "asset://saved.json", &scheduler)
            .ok());
  gneiss::editor::scene_mesh_binding loaded;
  const auto loaded_child = reopened.find_prefab_source(uuid(5), uuid(3));
  check(bool(loaded_child));
  check(gneiss::test_support::take_value(reopened.capture_mesh_binding(loaded_child->node), loaded)
            .ok());
  check(e::resource_uri(loaded.material) == "asset://b.json");
  check(e::resource_uri(loaded.mesh) == "asset://mesh2.json");
  const auto loaded_second = reopened.find_prefab_source(uuid(6), uuid(3));
  check(bool(loaded_second));
  check(gneiss::test_support::take_value(reopened.capture_mesh_binding(loaded_second->node), loaded)
            .ok());
  check(e::resource_uri(loaded.material) == "asset://a.json");
  check(history.undo().ok() && binding(child).mesh == before.mesh);
  check(request(child, "asset://a.json").ok());
  check(overrides() == 1);
  check(history.undo().ok() && binding(child).material == changed.material);
  history.clear();
  reopened.close();
  document.close();
}
}
int main() try {
  run(gneiss::tasks::execution_mode::cooperative);
  run(gneiss::tasks::execution_mode::thread_pool);
  prefab_edits(gneiss::tasks::execution_mode::cooperative);
  prefab_edits(gneiss::tasks::execution_mode::thread_pool);
  return 0;
} catch (const std::exception& error) {
  std::fprintf(stderr, "%s\n", error.what());
  return 1;
}
