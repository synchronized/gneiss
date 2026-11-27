// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "../support/document_prefab.hpp"
#include <gneiss/engine/core/meta/view.hpp>
#include "../support/movement_editor.hpp"
#include "../support/scene_instantiation.hpp"
#include "../support/value_result.hpp"
#include "documents/commands/author_property_edit.hpp"
#include "documents/prefab_edit.hpp"
#include "ui/panels/reflected_property_editor.hpp"
#include <algorithm>
#include <cstdio>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/meta/cap/enumeration.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/cap/reference.hpp>
#include <gneiss/engine/core/meta/object_type.hpp>
#include <gneiss/engine/core/meta/resolve_path.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/core/serialization/policy.hpp>
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/engine/function/scene/composition.hpp>
#include <gneiss/engine/function/scene/instantiation.hpp>
#include <gneiss/engine/resource/asset_file.hpp>
#include <gneiss/engine/resource/scene.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <source_location>
namespace e = gneiss;
namespace ed = gneiss::editor;
using namespace gneiss::test_support;
using p = e::property_id;
struct reference_settings : e::meta::object_type<reference_settings> {
  static constexpr std::string_view type_name = "reference_settings";
  static constexpr e::guid type_guid = e::guid::from_bytes({84, 20});
  float amount = 1;
  e::object_reference_value link;
};
struct reference_description
    : e::meta::object_type<reference_description, e::component_description_base> {
  static constexpr std::string_view type_name = "reference_description";
  static constexpr e::guid type_guid = e::guid::from_bytes({84, 21});
  e::ref<reference_settings> settings = e::make_ref<reference_settings>();
};
e::error register_reference_meta(e::meta::registry_builder& builder) {
  auto status = register_movement_meta(builder);
  if (status.failed())
    return status;
  status = e::meta::registration::type<reference_settings>(builder)
               .property<&reference_settings::amount>(p{1}, "amount")
               .property<&reference_settings::link>(p{2}, "link")
               .extend(gneiss::serialization::validation<[](const reference_settings& v) {
                 return v.amount >= 0 ? e::error::success : e::error::invalid_argument;
               }>)
               .commit();
  if (status.failed())
    return status;
  return e::meta::registration::type<reference_description>(builder)
      .base<e::component_description_base>()
      .property<&reference_description::settings>(p{1}, "settings")
      .commit();
}
e::component_operations<reference_description> reference_operations() {
  return {.validate = [](const reference_description&) -> e::error { return e::error::success; },
          .install = [](e::component_context& c, const reference_description& d) -> e::error {
            state(*c.target.owner())
                .emplace_or_replace<reference_description>(c.target.entity().get(), d);
            return e::error::success;
          },
          .capture = [](e::game_object target) -> e::result<std::optional<reference_description>> {
            auto* v = state(*target.owner()).get<reference_description>(target.entity().get());
            return v ? std::optional{*v} : std::nullopt;
          },
          .remove =
              [](e::game_object target) {
                return state(*target.owner()).remove<reference_description>(target.entity().get());
              },
          .equal =
              [](const reference_description& a, const reference_description& b) {
                return (!a.settings && !b.settings) ||
                       (a.settings && b.settings && a.settings->amount == b.settings->amount);
              },
          .properties = e::component_property_operations<reference_description>{}};
}
namespace {
int editor_preparations{};
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok)
    throw std::runtime_error("组件编辑测试失败，行=" + std::to_string(at.line()));
}
}
int main() try {
  gneiss::install_fatal_handler();
  const auto registry = e::create_engine_registry(register_reference_meta);
  check(registry.ok());
  const e::serialization::read_context reader{*registry};
  const e::serialization::write_context writer{*registry};
  check(e::register_scene_component(reference_operations()).ok());
  auto ops = operations();
  auto editor_ops = movement_editor();
  editor_ops.prepare =
      [](e::game_object,
         const e::component_description& value) -> e::result<e::component_description> {
    ++editor_preparations;
    return value;
  };
  check(ed::register_component_editor(std::move(editor_ops)).ok());
  check(ed::register_component_editor(
            {.type = reference_description::type_guid,
             .create_default = []() -> e::result<e::component_description> {
               return e::make_component_description(reference_description{});
             }})
            .ok());
  check(e::register_scene_component(ops).ok());
  // 覆盖候选只依赖领域描述；这里尚未创建 Application 或 World。
  {
    e::prefab_description source;
    source.uuid = e::guid::from_bytes({87, 1});
    source.root_uuid = e::guid::from_bytes({87, 2});
    e::game_object_description object;
    object.uuid = source.root_uuid;
    object.components.set(movement_description{});
    source.objects.push_back(object);
    e::prefab_reference_description reference;
    reference.uri = "asset://pure.prefab";
    const e::prefab_property_override speed{
        {.target = {object.uuid, movement_description::type_guid,
                    object.components.identity(*registry, movement_description::type_guid)},
         .path = {p{1}}},
        e::value{2.0F}};
    reference.overrides = {speed, speed};
    reference.overrides[1].operation = e::value{3.0F};
    reference.overrides.push_back(
        {{.target = {object.uuid, movement_description::type_guid,
                     object.components.identity(*registry, movement_description::type_guid)},
          .path = {p{5}, e::guid::from_bytes({87, 99}), p{2}}},
         e::value{7.0F}});
    auto replayed = e::replay_prefab_reference(*registry, source, reference);
    check(replayed && replayed->conflicts.size() == 1);
    const auto current = *replayed->description.objects[0].components.find(
        *registry, movement_description::type_guid);
    auto next = *current->get<movement_description>();
    next.speed = 4;
    auto prepared = gneiss::editor::prepare_prefab_component_edit(
        *registry, source, reference, object.uuid, current, e::make_component_description(next));
    check(prepared && prepared->reference.overrides.size() == 2 && prepared->conflicts.size() == 1);
    check(reference.overrides.size() == 3 &&
          source.objects[0].components.get<movement_description>()->speed == 1);
    auto new_current = e::make_component_description(next);
    next.speed = 5;
    auto second = gneiss::editor::prepare_prefab_component_edit(
        *registry, source, prepared->reference, object.uuid, new_current,
        e::make_component_description(next));
    check(second && second->reference.overrides.size() == 2 && second->conflicts.size() == 1);
    new_current = e::make_component_description(next);
    next.speed = 1;
    auto restored = gneiss::editor::prepare_prefab_component_edit(
        *registry, source, second->reference, object.uuid, new_current,
        e::make_component_description(next));
    check(restored && restored->reference.overrides.size() == 1 && restored->conflicts.size() == 1);
    next.speed = -1;
    auto invalid = gneiss::editor::prepare_prefab_component_edit(
        *registry, source, reference, object.uuid, current, e::make_component_description(next));
    check(!invalid && invalid.error() == e::error::invalid_argument);
    e::game_object_description child;
    child.uuid = e::guid::from_bytes({87, 3});
    child.parent.object = object.uuid;
    source.objects.push_back(child);
    auto root_edit = gneiss::editor::prepare_prefab_transform_edit(
        *registry, source, reference, object.uuid, object.transform, object.transform);
    check(!root_edit && root_edit.error() == e::error::invalid_argument);
    auto transformed_reference = reference;
    transformed_reference.overrides.push_back(
        {{.target = {child.uuid, e::math::transform::type_guid}, .path = {p{99}}}, e::value{3.0F}});
    auto transform = child.transform;
    transform.translation.x = 8;
    auto transformed = gneiss::editor::prepare_prefab_transform_edit(
        *registry, source, transformed_reference, child.uuid, child.transform, transform);
    check(transformed && transformed->conflicts.size() == 2 &&
          transformed->reference.overrides.size() == 5);
    auto effective = e::replay_prefab_reference(*registry, source, transformed->reference);
    check(effective && effective->description.objects[1].transform.translation.x == 8);
    auto reset_transform = gneiss::editor::prepare_prefab_transform_edit(
        *registry, source, transformed->reference, child.uuid, transform, child.transform);
    check(reset_transform && reset_transform->reference.overrides.size() == 4 &&
          reset_transform->conflicts.size() == 2);
    transform.scale.x = 0;
    auto invalid_transform = gneiss::editor::prepare_prefab_transform_edit(
        *registry, source, reference, child.uuid, child.transform, transform);
    check(!invalid_transform && invalid_transform.error() == e::error::invalid_argument);
    check(source.objects[1].transform.translation.x == 0 && reference.overrides.size() == 3);
    auto removed = reference;
    removed.component_overrides.push_back(
        {object.uuid,
         movement_description::type_guid,
         {},
         object.components.identity(*registry, movement_description::type_guid)});
    auto rejected = gneiss::editor::prepare_prefab_component_edit(*registry, source, removed,
                                                                  object.uuid, current, current);
    check(!rejected && rejected.error() == e::error::invalid_state);
    auto remove_candidate = gneiss::editor::prepare_prefab_component_override(
        *registry, source, reference, object.uuid, movement_description::type_guid, {}, true, {});
    check(remove_candidate && remove_candidate->reference.component_overrides.size() == 1 &&
          remove_candidate->reference.overrides.empty());
    auto restore_candidate = gneiss::editor::prepare_prefab_component_override(
        *registry, source, remove_candidate->reference, object.uuid,
        movement_description::type_guid, {}, false, {});
    check(restore_candidate && restore_candidate->reference.component_overrides.empty());
    auto invalid_remove = gneiss::editor::prepare_prefab_component_override(
        *registry, source, reference, e::guid::from_bytes({87, 100}),
        movement_description::type_guid, {}, true, {});
    check(!invalid_remove && invalid_remove.error() == e::error::not_found);
    auto local = reference;
    const auto camera = e::make_component_description(e::camera_description{{1.0F, 0.1F, 100.0F}});
    local.component_overrides.push_back(
        {object.uuid, e::camera_description::type_guid, camera, e::guid::generate()});
    auto add_candidate = gneiss::editor::prepare_prefab_component_override(
        *registry, source, reference, object.uuid, e::camera_description::type_guid, camera, false,
        {});
    check(add_candidate && add_candidate->reference.component_overrides.size() == 1 &&
          add_candidate->conflicts.size() == 1 && reference.component_overrides.empty());
    auto invalid_add = gneiss::editor::prepare_prefab_component_override(
        *registry, source, reference, object.uuid, e::camera_description::type_guid, camera, true,
        {});
    check(!invalid_add && invalid_add.error() == e::error::invalid_argument);
    const auto changed_camera =
        e::make_component_description(e::camera_description{{0.8F, 0.2F, 150.0F}});
    auto local_edit = gneiss::editor::prepare_prefab_component_edit(
        *registry, source, local, object.uuid, camera, changed_camera);
    check(local_edit && local_edit->reference.component_overrides.size() == 1 &&
          local_edit->reference.overrides.size() == reference.overrides.size() &&
          local_edit->conflicts.size() == 1);
    check((*local_edit->reference.component_overrides[0].added)
              ->get<e::camera_description>()
              ->settings.fov == 0.8F);
    check((*local.component_overrides[0].added)->get<e::camera_description>()->settings.fov ==
          1.0F);
  }
  // 候选编辑必须隔离内嵌引用；成功和失败均不得改变旧描述。
  {
    auto shared = e::make_ref<reference_settings>();
    reference_description description;
    description.settings = shared;
    auto original = e::make_component_description(description);
    auto change = [](e::meta::instance root) -> e::error {
      auto property = root.template capability<gneiss::meta::cap::object>()->member(p{1});
      if (!property)
        return property.error();
      auto reference = property->try_borrow().as_reference();
      if (!reference)
        return reference.error();
      auto target = reference->get();
      if (!target)
        return target.error();
      auto amount = target->template capability<gneiss::meta::cap::object>()->member(p{1});
      return amount ? amount->set(e::value{8.0F}) : amount.error();
    };
    auto changed = e::modify_component(*registry, original, change);
    check(changed && shared->amount == 1);
    check((*changed)->get<reference_description>()->settings->amount == 8);
    check((*changed)->get<reference_description>()->settings != shared);
    auto failed = e::modify_component(*registry, original, [&](e::meta::instance root) -> e::error {
      auto result = change(root);
      return result.failed() ? result : e::error::invalid_argument;
    });
    check(!failed && shared->amount == 1);
    e::component_descriptions collection{original};
    auto copied = collection;
    check(copied
              .update<reference_description>(*registry,
                                             [](auto& value) { value.settings->amount = 7; })
              .ok());
    check(shared->amount == 1 && copied.get<reference_description>()->settings->amount == 7);
    const auto accepted = *copied.begin();
    check(copied.update<reference_description>(*registry, [](auto& value) -> e::error {
      value.settings->amount = 12;
      return e::error::cancelled;
    }) == e::error::cancelled);
    check(*copied.begin() == accepted &&
          copied.get<reference_description>()->settings->amount == 7);
    check(copied.update<reference_description>(*registry, [](auto& value) {
      value.settings->amount = -1;
    }) == e::error::invalid_argument);
    check(*copied.begin() == accepted && shared->amount == 1);
    bool propagated = false;
    try {
      (void)copied.update<reference_description>(*registry, [](auto& value) {
        value.settings->amount = 3;
        throw std::runtime_error("edit rejected");
      });
    } catch (const std::runtime_error&) {
      propagated = true;
    }
    check(propagated);
    check(*copied.begin() == accepted);
    auto replacement = e::make_ref<reference_settings>();
    replacement->amount = 9;
    check(copied
              .update<reference_description>(*registry,
                                             [&](auto& value) { value.settings = replacement; })
              .ok());
    replacement->amount = 100;
    check(copied.get<reference_description>()->settings->amount == 9);
    check(copied.update<e::camera_description>(*registry, [](auto&) {}) == e::error::not_found);
  }
  std::shared_ptr<gneiss::app::application> app;
  check(gneiss::test_support::assign_value(gneiss::app::application::create({}, *registry), app)
            .ok());
  auto world_result = gneiss::create_native(app->registry());
  check(bool(world_result));
  auto world_owner = std::move(*world_result);
  auto& world = *world_owner;
  ed::scene_edit_session document;
  check(document.create_empty(*app, &world).ok());
  gneiss::entity_id node;
  check(document.create_node("movement", {}, node).ok());
  check(document
            .add_component_description(node, e::make_component_description(movement_description{}))
            .ok());
  auto runtime_components = e::capture_components(world, node);
  auto authored_components = document.components(node);
  check(runtime_components && authored_components &&
        runtime_components->identity(*registry, movement_description::type_guid) ==
            authored_components->identity(*registry, movement_description::type_guid));
  auto ordinary = document.selected_node()->uuid;
  ed::component_edit_target target{.object_uuid = ordinary,
                                   .component_type = movement_description::type_guid};
  ed::editor_command_history history;
  auto apply = [&](ed::property_edit edit, std::uint64_t serial = 0) {
    return ed::edit_component_description(document, history, world, target, edit, serial);
  };
  check(apply({.path = {p{1}}, .data = e::value{e::ref<e::meta::object>{}}}) ==
        e::error::invalid_argument);
  auto read = [&]() -> movement_description {
    auto location =
        target.instance_uuid
            ? document.find_prefab_source(target.instance_uuid, target.source_uuid)->node
            : document.find_node(target.object_uuid)->node;
    node = location;
    auto components = document.components(node);
    check(components.has_value());
    check(components->get<movement_description>() != nullptr);
    return *components->get<movement_description>();
  };
  auto components = document.components(node);
  check(components && components->size() == 1);
  auto view = (*components->begin())->view(*registry);
  check(view.has_value());
  auto fields = view->type().template capability<gneiss::meta::cap::object>().properties();
  check(!fields.empty() && fields.size() == 6 && fields[1].type().is_enum());
  check(fields[1].type().capability<gneiss::meta::cap::enumeration>().entries().size() == 2);
  check(apply({.path = {p{1}}, .data = e::value{3.0F}}, 1).ok());
  check(apply({.path = {p{1}}, .data = e::value{4.0F}}, 1).ok());
  check(history.size() == 1 && read().speed == 4 && document.is_dirty());
  check(history.undo().ok() && read().speed == 1);
  check(history.redo().ok() && read().speed == 4);
  // 两次编辑以及撤销、重做都走组件编辑适配。
  check(editor_preparations == 4);
  // 属性历史不能覆盖未参与该命令的独立修改。
  auto independently_changed = read();
  independently_changed.settings.maximum = 20;
  check(
      document.set_component_description(node, e::make_component_description(independently_changed))
          .ok());
  check(history.undo() == e::error::invalid_state && read().speed == 4 &&
        read().settings.maximum == 20);
  check(history.clear(false).ok());

  check(apply({.path = {p{2}}, .data = e::value{std::int64_t{1}}}).ok());
  check(read().mode == movement_mode::run);
  check(apply({.path = {p{3}, p{1}}, .data = e::value{6.0F}}).ok());
  check(read().settings.acceleration == 6);
  check(apply({.path = {p{4}, std::size_t{1}}, .data = e::value{8.0F}}).ok());
  check(read().samples[1] == 8);
  auto size = history.size();
  check(apply({.path = {p{4}, std::size_t{99}}, .data = e::value{9.0F}}).failed());
  check(apply({.path = {p{1}}, .data = e::value{-1.0F}}) == e::error::invalid_argument);
  check(history.size() == size && read().speed == 4);
  // Prefab 使用同一个注册组件和编辑命令，不写专用分支。
  auto prefab = std::make_shared<e::prefab_description>();
  prefab->uuid = e::guid::from_bytes({85, 1});
  prefab->root_uuid = e::guid::from_bytes({85, 2});
  e::game_object_description root;
  root.uuid = prefab->root_uuid;
  root.components.set(movement_description{});
  prefab->objects.push_back(root);
  e::game_object_description reference;
  reference.uuid = e::guid::from_bytes({85, 3});
  reference.prefab.emplace();
  reference.prefab->uri = "asset://movement.prefab";
  const std::array<gneiss::editor::scene_mesh_binding, 1> bindings{};
  check(gneiss::test_support::take_value(
            gneiss::test_support::place_document_prefab(
                document, reference, e::prefab_asset_ref{prefab}, bindings, false),
            node)
            .ok());
  check(document.validate_selection().ok());
  check(history.clear().ok());
  target = {.instance_uuid = reference.uuid,
            .source_uuid = root.uuid,
            .component_type = movement_description::type_guid};
  check(apply({.path = {p{3}, p{1}}, .data = e::value{7.0F}}).ok());
  check(apply({.path = {p{4}, std::size_t{1}}, .data = e::value{9.0F}}).ok());
  check(read().settings.acceleration == 7 && read().samples[1] == 9);
  check(prefab->objects[0].components.get<movement_description>()->samples[1] == 2);
  auto snapshot = [&] {
    // 持久化覆盖以文档为准，运行实例只接收有效组件。
    auto bytes = document.serialize();
    check(bytes.has_value());
    auto decoded = gneiss::asset_file::deserialize<e::scene_description>(
        reader, std::as_bytes(std::span{bytes->data(), bytes->size()}));
    check(decoded.has_value());
    return *decoded;
  };
  auto override_count = [&] {
    auto saved = snapshot();
    for (auto& object : saved.objects)
      if (object.prefab)
        return object.prefab->overrides.size();
    throw std::runtime_error("找不到 Prefab");
  };
  check(override_count() == 2);
  check(history.undo().ok() && override_count() == 1 && read().samples[1] == 2);
  check(history.redo().ok() && override_count() == 2);
  (void)read();
  // 实际绘制反射控件并点击序列元素的 Restore Source，控件只产生操作值。
  auto current = document.components(node);
  auto current_view = (*current->begin())->view(*registry);
  auto source_view = (*prefab->objects[0].components.begin())->view(*registry);
  check(current_view && source_view);
  // 只绘制本次测试的序列，避免依赖组件其他字段的绘制顺序。
  auto current_samples = e::meta::resolve_path(*current_view, ed::property_path{p{4}});
  auto source_samples = e::meta::resolve_path(*source_view, ed::property_path{p{4}});
  check(current_samples && source_samples);
  *current_view = current_samples->try_borrow_const();
  *source_view = source_samples->try_borrow_const();
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {1200, 900};
  io.DeltaTime = 1.0F / 60;
  unsigned char* pixels;
  int width, height;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  e::error status = e::error::success;
  std::uint64_t serial = 1;
  std::optional<ed::property_edit> requested;
  ImVec2 button;
  const auto draw = [&] {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({1100, 850});
    ImGui::Begin("Components");
    auto pending =
        ed::draw_reflected_properties(*current_view, "Movement", serial, status, {}, &*source_view);
    if (pending) {
      pending->path.insert(pending->path.begin(), p{4});
      requested = std::move(pending);
    }
    button = GImGui->LastItemData.Rect.GetCenter();
    ImGui::End();
    ImGui::Render();
  };
  draw();
  draw();
  check(status.ok() && ImGui::GetDrawData()->TotalVtxCount > 0);
  io.AddMousePosEvent(button.x, button.y);
  io.AddMouseButtonEvent(0, true);
  draw();
  io.AddMouseButtonEvent(0, false);
  draw();
  check(requested && requested->path == ed::property_path{p{4}, std::size_t{1}});
  check(read().samples[1] == 9);
  check(apply(*requested).ok() && read().samples[1] == 2 && override_count() == 1);
  check(history.undo().ok() && read().samples[1] == 9 && override_count() == 2);
  ImGui::DestroyContext();
  // 同时恢复嵌套对象多个叶字段，仍通过同一命令和稀疏覆盖。
  check(apply({.path = {p{3}},
               .object_type = e::runtime_type_of<movement_settings>(),
               .object = gneiss::make_ref<movement_settings>()})
            .ok());
  check(read().settings.acceleration == 1 && override_count() == 1);
  check(history.undo().ok() && read().settings.acceleration == 7);
  // 序列结构变更保存整列表快照，并支持撤销恢复原长度。
  auto replacement = read();
  replacement.samples.push_back(3);
  check(apply({.path = {},
               .object_type = e::runtime_type_of<movement_description>(),
               .object = gneiss::make_ref<movement_description>(replacement)})
            .ok());
  check(read().samples.size() == 3);
  check(history.undo().ok() && read().samples.size() == 2);
  // 两个相互约束的字段必须整体覆盖，不能按路径顺序提前校验中间态。
  check(apply({.path = {p{3}},
               .object_type = e::runtime_type_of<movement_settings>(),
               .object = gneiss::make_ref<movement_settings>(movement_settings{20, 30})})
            .ok());
  auto invalid = snapshot();
  auto invalid_prefab = std::ranges::find_if(
      invalid.objects, [](const auto& value) { return value.prefab.has_value(); });
  check(invalid_prefab != invalid.objects.end());
  invalid_prefab->prefab->overrides.front().key.path = {p{0}};
  check(!gneiss::asset_file::serialize_bytes(writer, invalid));
  auto valid_bytes = gneiss::asset_file::serialize_bytes(writer, snapshot());
  check(valid_bytes.has_value());
  std::string malformed(reinterpret_cast<const char*>(valid_bytes->data()), valid_bytes->size());
  auto path_start = malformed.find("\"path\"");
  check(path_start != std::string::npos);
  auto array_start = malformed.find('[', path_start), array_end = malformed.find(']', array_start);
  malformed.replace(array_start, array_end - array_start + 1, R"([{"index":-1}])");
  auto rejected = gneiss::asset_file::deserialize<e::scene_description>(
      reader, std::as_bytes(std::span{malformed.data(), malformed.size()}));
  check(!rejected && rejected.error().path.find("/path") != std::string::npos);
  e::scene_content prepared;
  prepared.description = e::asset_ref<const e::scene_description>{
      std::make_shared<const e::scene_description>(snapshot())};
  prepared.prefabs.emplace(
      reference.prefab->uri,
      e::scene_prefab_dependency{.resource = {}, .description = e::prefab_asset_ref{prefab}});
  auto receipt =
      gneiss::test_support::scene_fixture::instantiate_scene(world, std::move(prepared), {});
  check(bool(receipt));
  const auto loaded = receipt->instance;
  const auto root_binding = std::ranges::find_if(receipt->objects, [&](const auto& object) {
    return object.object == reference.uuid && object.source == prefab->root_uuid;
  });
  check(root_binding != receipt->objects.end());
  auto loaded_node = root_binding->entity;
  auto reloaded = e::capture_components(world, loaded_node);
  check(reloaded && reloaded->get<movement_description>()->settings.acceleration == 20 &&
        reloaded->get<movement_description>()->samples[1] == 9);
  const auto ordinary_binding = std::ranges::find_if(receipt->objects, [&](const auto& binding) {
    return binding.object == ordinary && !binding.source;
  });
  check(ordinary_binding != receipt->objects.end());
  loaded_node = ordinary_binding->entity;
  reloaded = e::capture_components(world, loaded_node);
  check(reloaded && reloaded->get<movement_description>()->mode == movement_mode::run &&
        reloaded->get<movement_description>()->speed == 4);
  loaded.unload();
  check(!loaded.is_valid());
  gneiss::editor::scene_subtree_snapshot removed_prefab;
  check(document.destroy_subtree(document.find_prefab_root(reference.uuid)->node, removed_prefab)
            .ok());
  check(document.validate_selection().ok());
  check(history.undo() == e::error::invalid_state);
  {
    gneiss::entity_id ref_node;
    check(document.create_node("reference", {}, ref_node).ok());
    auto id = document.selected_node()->uuid;
    check(document
              .add_component_description(ref_node,
                                         e::make_component_description(reference_description{}))
              .ok());
    check(document.remove_component_description(ref_node, reference_description::type_guid) ==
          e::error::unsupported);
    check(document.components(ref_node)->get<reference_description>() != nullptr);
    ed::component_edit_target ref_target{.object_uuid = id,
                                         .component_type = reference_description::type_guid};
    ed::editor_command_history ref_history;
    auto ref_current = [&] {
      ref_node = document.find_node(id)->node;
      auto list = document.components(ref_node);
      check(bool(list));
      return list->get<reference_description>()->settings;
    };
    auto initial = ref_current();
    e::value input{e::ref<e::meta::object>{initial}};
    auto changed =
        ed::edit_reference_snapshot(*registry, input, {.path = {p{1}}, .data = e::value{5.0F}});
    check(changed.has_value() && initial->amount == 1);
    check(ed::edit_component_description(document, ref_history, world, ref_target,
                                         {.path = {p{1}}, .data = *changed}, 0)
              .ok());
    initial->amount = 99;
    dynamic_cast<reference_settings*>(std::get<e::ref<e::meta::object>>(changed->payload).get())
        ->amount = 88;
    check(ref_current()->amount == 5);
    auto installed = ref_current();
    installed->amount = 77;
    check(ref_history.undo().ok() && ref_current()->amount == 1);
    ref_current()->amount = 66;
    check(ref_history.redo().ok() && ref_current()->amount == 5);
    auto ref_rejected =
        ed::edit_reference_snapshot(*registry, input, {.path = {p{1}}, .data = e::value{-1.0F}});
    check(!ref_rejected && initial->amount == 99);
    auto read_ref = e::read_component_property(world, entity(world, ref_node),
                                               reference_description::type_guid, p{1});
    check(read_ref && read_ref->kind() == e::value_kind::object);
    check(e::write_component_property(world, entity(world, ref_node),
                                      reference_description::type_guid, p{1},
                                      e::value{e::ref<e::meta::object>{}})
              .ok());
    // 实际绘制引用及空引用，面板不直接改变共享对象。
    ImGui::CreateContext();
    auto& ref_io = ImGui::GetIO();
    ref_io.IniFilename = nullptr;
    ref_io.DisplaySize = {800, 600};
    ref_io.DeltaTime = 1.0F / 60;
    unsigned char* ref_pixels;
    int ref_width, ref_height;
    ref_io.Fonts->GetTexDataAsRGBA32(&ref_pixels, &ref_width, &ref_height);
    auto ref_view = e::meta::view(*registry, std::as_const(input));
    std::uint64_t ref_serial = 0;
    e::error ref_status = e::error::success;
    ImGui::NewFrame();
    ImGui::Begin("References");
    auto emitted = ed::draw_reflected_properties(ref_view, "Object", ref_serial, ref_status);
    e::ref<reference_settings> empty;
    auto empty_view = e::meta::view(*registry, std::as_const(empty));
    (void)ed::draw_reflected_properties(empty_view, "Empty", ref_serial, ref_status);
    ImGui::End();
    ImGui::Render();
    ImGui::DestroyContext();
    check(!emitted && ref_status.ok() && initial->amount == 99);
  }
  // 缺失稳定元素的旧覆盖仍保留；修改同组件的其他字段不得吞掉冲突。
  {
    auto conflict_reference = reference;
    conflict_reference.uuid = e::guid::from_bytes({85, 99});
    conflict_reference.prefab->overrides = {
        {.key = {.target = {.source_node_uuid = root.uuid,
                            .target_type_guid = movement_description::type_guid,
                            .component_uuid = root.components.identity(
                                *registry, movement_description::type_guid)},
                 .path = {p{5}, e::guid::from_bytes({85, 100}), p{2}}},
         .operation = e::value{7.0F}}};
    auto created = gneiss::test_support::place_document_prefab(
        document, conflict_reference, e::prefab_asset_ref{prefab}, bindings, false);
    check(bool(created));
    node = *created;
    target = {.instance_uuid = conflict_reference.uuid,
              .source_uuid = root.uuid,
              .component_type = movement_description::type_guid};
    check(history.clear().ok());
    check(apply({.path = {p{1}}, .data = e::value{4.0F}}).ok());
    auto conflict_count = [&] {
      auto snapshot = document.capture_content();
      check(bool(snapshot));
      auto composed = ed::compose_scene_document(*snapshot);
      check(bool(composed));
      auto found = composed->conflicts.find(conflict_reference.uuid);
      return found == composed->conflicts.end() ? std::size_t{} : found->second.size();
    };
    check(conflict_count() == 1 && read().speed == 4);
    check(history.undo().ok() && conflict_count() == 1 && read().speed == 1);
    check(history.redo().ok() && conflict_count() == 1 && read().speed == 4);
  }
  // 真实子树复制通过领域重映射修正内嵌引用，撤销恢复仍保持原身份。
  {
    gneiss::entity_id original_node;
    check(document.create_node("linked", {}, original_node).ok());
    auto original_info = document.query_node(original_node);
    auto content = document.capture_content();
    check(content.has_value());
    auto scene_data = content->description();
    check(original_info && scene_data);
    reference_description linked;
    linked.settings->link = {scene_data->uuid, original_info->uuid};
    check(document.add_component_description(original_node, e::make_component_description(linked))
              .ok());
    gneiss::entity_id copied_node;
    check(document.duplicate_subtree(original_node, {}, copied_node).ok());
    auto copied_info = document.query_node(copied_node);
    auto copied_components = document.components(copied_node);
    auto original_components = document.components(original_node);
    check(copied_info && copied_components && original_components);
    const auto* copied = copied_components->get<reference_description>();
    const auto* original = original_components->get<reference_description>();
    check(copied && original && copied_info->uuid != original_info->uuid);
    check(copied->settings->link == e::object_reference_value{scene_data->uuid, copied_info->uuid});
    check(original->settings->link ==
          e::object_reference_value{scene_data->uuid, original_info->uuid});
  }
  return 0;
} catch (const std::exception& failure) {
  std::fprintf(stderr, "%s\n", failure.what());
  return 1;
}
