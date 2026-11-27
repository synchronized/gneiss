// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../support/engine_registry.hpp"
#include "../support/value_result.hpp"
#include "ui/viewport/transform_gizmo_view.hpp"
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/rid.hpp>
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/scene/world.hpp>

#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/math/transform.hpp>

#include <imgui.h>

#include <cmath>

int main() try {
  using namespace gneiss;
  using namespace gneiss::editor;
  std::shared_ptr<gneiss::app::application> app;
  gneiss::world_owner world_owner;
  gneiss::world* world_handle = nullptr;
  scene_edit_session session;
  editor_command_history history;
  transform_gizmo_drag drag;
  entity_id first;
  entity_id second;
  gneiss::app::configuration desc;
  if (gneiss::error{
          gneiss::test_support::assign_value(
              gneiss::app::application::create(desc, gneiss::test_support::make_engine_registry()),
              app)}
          .failed() ||
      gneiss::test_support::assign_value(gneiss::create_native(app->registry()), world_owner)
          .failed() ||
      (world_handle = world_owner.get()) == nullptr ||
      session.create_empty(*app, world_handle).failed() ||
      session.create_node("First", {}, first).failed() ||
      session.create_node("Second", {}, second).failed() || session.select(first).failed()) {
    return 1;
  }
  bool wait_release = false;
  gneiss::error error = gneiss::error::success;
  gneiss::math::transform camera = {};
  camera.translation[2] = 5.0F;
  const transform_gizmo_context context{
      .session = session,
      .history = history,
      .drag = drag,
      .camera = camera,
      .operation = transform_gizmo_operation::translate,
      .wait_release = wait_release,
      .error = error,
  };
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {1024.0F, 768.0F};
  io.DeltaTime = 1.0F / 60.0F;
  unsigned char* pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  const auto first_uuid = session.query_node(first)->uuid;
  const auto draw = [&](ImVec2 size) {
    ImGui::NewFrame();
    begin_transform_gizmo_frame();
    ImGui::SetNextWindowSize({900.0F, 700.0F});
    ImGui::Begin("Scene");
    const auto active = draw_transform_gizmo(context, {0.0F, 0.0F}, size);
    ImGui::End();
    ImGui::Render();
    return active;
  };
  (void)draw({900.0F, 700.0F});
  if (error.failed() || drag.is_active() || history.can_undo()) {
    ImGui::DestroyContext();
    return 2;
  }
  gneiss::math::transform moved = {};
  moved.translation[0] = 2.0F;
  gizmo_matrix matrix{};
  if (transform_to_gizmo_matrix(moved, matrix).failed() || drag.begin(session).failed() ||
      drag.preview(session, matrix).failed() || session.select(second).failed()) {
    ImGui::DestroyContext();
    return 3;
  }
  // 选择切换会提交原目标的拖动，而不会把预览写入新选择。
  if (!draw({900.0F, 700.0F}) || error.failed() || drag.is_active() || history.size() != 1U ||
      wait_release || history.undo().failed()) {
    ImGui::DestroyContext();
    return 4;
  }
  gneiss::math::transform actual = {};
  if (session.get_world_transform(session.find_node(first_uuid)->node, actual).failed() ||
      std::abs(actual.translation[0]) > 0.0001F ||
      session.select(session.find_node(first_uuid)->node).failed() ||
      drag.begin(session).failed() || drag.preview(session, matrix).failed()) {
    ImGui::DestroyContext();
    return 5;
  }
  // 隐藏/零尺寸视口同样收尾，不能留下活跃预览。
  if (draw({0.0F, 0.0F}) || error.failed() || drag.is_active() || !history.can_undo()) {
    ImGui::DestroyContext();
    return 6;
  }
  reset_transform_gizmo();
  ImGui::DestroyContext();
  history.clear();
  session.close();
  return 0;
} catch (...) {
  if (ImGui::GetCurrentContext() != nullptr) {
    ImGui::DestroyContext();
  }
  return 7;
}
