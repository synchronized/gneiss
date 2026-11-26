// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../support/protocol_registry.hpp"
#include "runtime/runtime_process.hpp"
#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>

#include <gneiss/engine/core/base/rid.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>

using gneiss::test_support::protocol_registry;

namespace {

using namespace std::chrono_literals;

struct temporary_directory final {
  std::filesystem::path path;
  ~temporary_directory() { std::filesystem::remove_all(path); }
};

std::uint64_t latest_progress(const gneiss::host::runtime_process& process,
                              std::uint64_t session_id) {
  // Console 是有界环形历史；满载后条数不再增长，使用记录身份判断是否收到新日志。
  for (auto entry = process.console().entries().rbegin();
       entry != process.console().entries().rend(); ++entry) {
    if (entry->session_id == session_id &&
        entry->kind == gneiss::editor::console_entry_kind::structured &&
        entry->event.category == "runtime_progress" &&
        entry->event.message.starts_with("Lantern Gallery 运行帧=")) {
      return entry->id;
    }
  }
  return 0U;
}

template <typename Predicate>
bool pump_until(gneiss::host::runtime_process& process, std::chrono::milliseconds timeout,
                Predicate&& predicate,
                std::source_location location = std::source_location::current()) {
  const auto start = std::chrono::steady_clock::now();
  const auto deadline = start + timeout;
  int previous_control = -1;
  int previous_scene = -1;
  while (std::chrono::steady_clock::now() < deadline) {
    process.update();
    const auto control = static_cast<int>(process.control_state());
    const auto scene = static_cast<int>(process.scene_load_status().phase);
    if (control != previous_control || scene != previous_scene) {
      // 保留原期限，按调用点记录首次/再次启动及关闭的阶段变化，辅助区分加载与协议等待。
      std::fprintf(
          stderr, "Lantern 等待：line=%u elapsed_ms=%.3f control=%d scene=%d running=%d\n",
          location.line(),
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
              .count(),
          control, scene, process.is_running() ? 1 : 0);
      previous_control = control;
      previous_scene = scene;
    }
    if (predicate()) {
      return true;
    }
    std::this_thread::sleep_for(10ms);
  }
  process.update();
  const bool completed = predicate();
  if (!completed) {
    std::fprintf(stderr, "Lantern 等待超时：line=%u limit_ms=%lld control=%d scene=%d exit=%d\n",
                 location.line(), static_cast<long long>(timeout.count()),
                 static_cast<int>(process.control_state()),
                 static_cast<int>(process.scene_load_status().phase), process.exit_code());
  }
  return completed;
}

bool stop_session(gneiss::host::runtime_process& process) {
  if (process.request_stop() != gneiss::error::success) {
    return false;
  }
  return pump_until(process, 5s, [&] { return !process.is_running(); }) &&
         process.exit_code() == 0 && process.received_shutdown_complete();
}

std::optional<std::array<float, 4>> root_rotation(const gneiss::host::runtime_process& process) {
  const auto& nodes = process.scene_mirror().nodes();
  const auto root =
      std::ranges::find_if(nodes, [](const auto& node) { return !node.parent.is_valid(); });
  if (root == nodes.end()) {
    return std::nullopt;
  }
  return root->local_transform.rotation;
}

const gneiss::editor::runtime_scene_node* root_node(const gneiss::host::runtime_process& process) {
  const auto& nodes = process.scene_mirror().nodes();
  const auto root =
      std::ranges::find_if(nodes, [](const auto& node) { return !node.parent.is_valid(); });
  return root == nodes.end() ? nullptr : &*root;
}

const gneiss::editor::runtime_scene_node*
prefab_source(const gneiss::host::runtime_process& process, gneiss::guid instance_uuid,
              gneiss::guid source_uuid) {
  const auto& nodes = process.scene_mirror().nodes();
  const auto found = std::ranges::find_if(nodes, [&](const auto& node) {
    return node.prefab_instance_uuid == instance_uuid &&
           node.prefab_source_node_uuid == source_uuid;
  });
  return found == nodes.end() ? nullptr : &*found;
}

gneiss::editor::runtime_property_key transform_key(const gneiss::editor::runtime_scene_node& node,
                                                   std::uint32_t field_id) {
  gneiss::editor::runtime_property_key key{
      .object = {node.id.value, node.id.generation}, .type_id = {}, .field_id = field_id};
  const auto type_id = gneiss::math::transform::type_guid;
  std::ranges::copy(type_id.bytes(), key.type_id.begin());
  return key;
}

bool wait_for_applied(gneiss::host::runtime_process& process,
                      const gneiss::editor::runtime_property_key& key) {
  return pump_until(process, 3s, [&] {
    const auto* edit = process.property_edit(key);
    return edit != nullptr && edit->state == gneiss::editor::runtime_property_edit_state::applied;
  });
}

bool rotation_changed(const std::array<float, 4>& left,
                      const std::array<float, 4>& right) noexcept {
  constexpr float tolerance = 0.0001F;
  for (std::size_t index = 0U; index < left.size(); ++index) {
    if (std::abs(left[index] - right[index]) > tolerance) {
      return true;
    }
  }
  return false;
}

[[nodiscard]] std::string read_text(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

[[nodiscard]] bool write_text(const std::filesystem::path& path, std::string_view text) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream.write(text.data(), static_cast<std::streamsize>(text.size()));
  return static_cast<bool>(stream);
}

[[nodiscard]] bool replace_once(std::string& text, std::string_view before,
                                std::string_view after) {
  const auto position = text.find(before);
  if (position == std::string::npos) {
    return false;
  }
  text.replace(position, before.size(), after);
  return true;
}

[[nodiscard]] bool wait_for_asset_state(gneiss::host::runtime_process& process,
                                        gneiss::host::runtime_asset_reload_state expected) {
  return pump_until(process, 3s, [&] { return process.asset_reload_status().state == expected; });
}

int report_failure(const gneiss::host::runtime_process& process, int code,
                   std::source_location location = std::source_location::current()) {
  std::fprintf(
      stderr,
      "Lantern 工作流失败：line=%u code=%d state=%d running=%d exit_code=%d reload=%d scene=%d\n",
      location.line(), code, static_cast<int>(process.control_state()),
      process.is_running() ? 1 : 0, process.exit_code(),
      static_cast<int>(process.asset_reload_status().state),
      static_cast<int>(process.scene_load_status().phase));
  for (const auto& entry : process.console().entries()) {
    if (entry.kind == gneiss::editor::console_entry_kind::raw) {
      std::fprintf(stderr, "console[raw]=%s\n", entry.raw_text.c_str());
    } else {
      std::fprintf(stderr, "console[%s][%s]=%s\n", entry.event.source.c_str(),
                   entry.event.category.c_str(), entry.event.message.c_str());
    }
  }
  return code;
}

} // namespace

int main() try {
  const auto temporary_project =
      std::filesystem::temp_directory_path() /
      ("gneiss-lantern-structural-workflow-" +
       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  const temporary_directory cleanup{temporary_project};
  std::filesystem::copy(std::filesystem::path{GNEISS_LANTERN_PROJECT}, temporary_project,
                        std::filesystem::copy_options::recursive);
  gneiss::host::runtime_process process{protocol_registry()};
  const gneiss::editor::runtime_launch_request request{temporary_project};
  const std::filesystem::path runtime{GNEISS_LANTERN_RUNTIME};

  const auto start_result = process.start(runtime, request);
  if (start_result != gneiss::error::success || !pump_until(process, 5s, [&] {
        return process.control_state() == gneiss::host::runtime_control_state::running;
      })) {
    std::fprintf(stderr, "Runtime 启动失败：result=%d state=%d running=%d exit_code=%d\n",
                 start_result.code(), static_cast<int>(process.control_state()),
                 process.is_running() ? 1 : 0, process.exit_code());
    for (const auto& entry : process.console().entries()) {
      if (entry.kind == gneiss::editor::console_entry_kind::raw) {
        std::fprintf(stderr, "console[raw]=%s\n", entry.raw_text.c_str());
      } else {
        std::fprintf(stderr, "console[%s][%s]=%s\n", entry.event.source.c_str(),
                     entry.event.category.c_str(), entry.event.message.c_str());
      }
    }
    return report_failure(process, 1);
  }
  const auto first_session = process.console().current_session_id();
  // 0.44 的场景源版本复验发生在首个快照前；Debug 构建需要更长的启动窗口。
  if (!pump_until(process, 8s, [&] {
        return latest_progress(process, first_session) >= 1U &&
               root_rotation(process).has_value() && process.statistics().fixed_update_count != 0U;
      })) {
    std::fprintf(stderr, "未在时限内收到首个 Runtime 场景与进度快照\n");
    for (const auto& node : process.scene_mirror().nodes()) {
      std::fprintf(stderr, "node=%s instance=%s source=%s\n", node.uuid.string().c_str(),
                   node.prefab_instance_uuid.string().c_str(),
                   node.prefab_source_node_uuid.string().c_str());
    }
    return report_failure(process, 2);
  }
  const auto initial_rotation = *root_rotation(process);
  if (!pump_until(process, 3s, [&] {
        return prefab_source(process, *gneiss::guid::parse("20000000-0000-4000-8000-000000000010"),
                             *gneiss::guid::parse("21000000-0000-4000-8000-000000000002")) !=
                   nullptr &&
               prefab_source(process, *gneiss::guid::parse("20000000-0000-4000-8000-000000000020"),
                             *gneiss::guid::parse("21000000-0000-4000-8000-000000000003")) !=
                   nullptr &&
               prefab_source(process, *gneiss::guid::parse("20000000-0000-4000-8000-000000000030"),
                             *gneiss::guid::parse("21000000-0000-4000-8000-000000000004")) !=
                   nullptr;
      })) {
    std::fprintf(stderr, "未在时限内收到三个 Prefab 来源节点\n");
    return report_failure(process, 2);
  }
  const auto* left_body =
      prefab_source(process, *gneiss::guid::parse("20000000-0000-4000-8000-000000000010"),
                    *gneiss::guid::parse("21000000-0000-4000-8000-000000000002"));
  const auto* center_frame =
      prefab_source(process, *gneiss::guid::parse("20000000-0000-4000-8000-000000000020"),
                    *gneiss::guid::parse("21000000-0000-4000-8000-000000000003"));
  const auto* right_glass =
      prefab_source(process, *gneiss::guid::parse("20000000-0000-4000-8000-000000000030"),
                    *gneiss::guid::parse("21000000-0000-4000-8000-000000000004"));
  if (left_body == nullptr || center_frame == nullptr || right_glass == nullptr ||
      left_body->local_transform.translation[0] != -5.0F ||
      center_frame->local_transform.scale[0] != 1.15F ||
      right_glass->local_transform.translation[1] != 20.0F) {
    std::fprintf(stderr, "Prefab 覆盖值与作者场景不一致：left=%g center=%g right=%g\n",
                 left_body == nullptr ? 0.0 : left_body->local_transform.translation[0],
                 center_frame == nullptr ? 0.0 : center_frame->local_transform.scale[0],
                 right_glass == nullptr ? 0.0 : right_glass->local_transform.translation[1]);
    return report_failure(process, 2);
  }
  const auto root_identity = root_node(process)->id;
  const auto glass_identity = right_glass->id;
  const auto scene_path = temporary_project / "assets" / "scenes" / "gallery.scene.json";
  auto scene_text = read_text(scene_path);
  if (!replace_once(scene_text, "Lantern Pivot", "Lantern Pivot Reloaded") ||
      !write_text(scene_path, scene_text)) {
    return report_failure(process, 2);
  }
  const std::array<std::string, 1U> scene_revision{"asset://scenes/gallery.scene.json"};
  if (process.publish_asset_revision(scene_revision) != gneiss::error::success ||
      !wait_for_asset_state(process, gneiss::host::runtime_asset_reload_state::applied) ||
      !pump_until(process, 3s, [&] {
        const auto* root = root_node(process);
        return root != nullptr && root->name == "Lantern Pivot Reloaded" &&
               root->id == root_identity;
      })) {
    return report_failure(process, 2);
  }

  const auto prefab_path = temporary_project / "assets" / "prefabs" / "lantern.prefab.json";
  const auto valid_prefab = read_text(prefab_path);
  auto updated_prefab = valid_prefab;
  if (!replace_once(updated_prefab, "Lantern Glass", "Lantern Glass Reloaded") ||
      !write_text(prefab_path, updated_prefab)) {
    return report_failure(process, 2);
  }
  const std::array<std::string, 1U> prefab_revision{"asset://prefabs/lantern.prefab.json"};
  if (process.publish_asset_revision(prefab_revision) != gneiss::error::success ||
      !wait_for_asset_state(process, gneiss::host::runtime_asset_reload_state::applied) ||
      !pump_until(process, 3s, [&] {
        const auto* glass =
            prefab_source(process, *gneiss::guid::parse("20000000-0000-4000-8000-000000000030"),
                          *gneiss::guid::parse("21000000-0000-4000-8000-000000000004"));
        return glass != nullptr && glass->name == "Lantern Glass Reloaded" &&
               glass->id == glass_identity && glass->local_transform.translation[1] == 20.0F;
      })) {
    return report_failure(process, 2);
  }
  if (!write_text(prefab_path, "{invalid") ||
      process.publish_asset_revision(prefab_revision) != gneiss::error::success ||
      !wait_for_asset_state(process, gneiss::host::runtime_asset_reload_state::failed)) {
    return report_failure(process, 2);
  }
  const auto* preserved_glass =
      prefab_source(process, *gneiss::guid::parse("20000000-0000-4000-8000-000000000030"),
                    *gneiss::guid::parse("21000000-0000-4000-8000-000000000004"));
  if (preserved_glass == nullptr || preserved_glass->name != "Lantern Glass Reloaded" ||
      preserved_glass->id != glass_identity || !write_text(prefab_path, valid_prefab) ||
      process.publish_asset_revision(prefab_revision) != gneiss::error::success ||
      !wait_for_asset_state(process, gneiss::host::runtime_asset_reload_state::applied)) {
    return report_failure(process, 2);
  }
  if (!process.supports_property_editing() || !pump_until(process, 3s, [&] {
        const auto current = root_rotation(process);
        return current.has_value() && rotation_changed(initial_rotation, *current);
      })) {
    return report_failure(process, 2);
  }
  const auto* running_root = root_node(process);
  if (running_root == nullptr) {
    return report_failure(process, 2);
  }
  const auto running_edit_key =
      transform_key(*running_root, gneiss::meta::resolve<gneiss::math::transform>()
                                       .capability<gneiss::meta::cap::object>()
                                       .find_property("translation")
                                       .id()
                                       .get());
  const auto rotation_edit_key =
      transform_key(*running_root, gneiss::meta::resolve<gneiss::math::transform>()
                                       .capability<gneiss::meta::cap::object>()
                                       .find_property("rotation")
                                       .id()
                                       .get());
  if (process.request_property_write(running_edit_key, 1U,
                                     {std::array<float, 3>{0.5F, 0.25F, -0.5F}}) !=
          gneiss::error::success ||
      !wait_for_applied(process, running_edit_key) ||
      process.request_property_write(rotation_edit_key, 1U,
                                     {std::array<float, 4>{0.0F, 0.0F, 0.0F, 1.0F}}) !=
          gneiss::error::success ||
      !wait_for_applied(process, rotation_edit_key) ||
      !pump_until(process, 3s,
                  [&] {
                    const auto current = root_rotation(process);
                    return current.has_value() &&
                           rotation_changed(std::array<float, 4>{0.0F, 0.0F, 0.0F, 1.0F}, *current);
                  }) ||
      process.request_pause() != gneiss::error::success || !pump_until(process, 3s, [&] {
        return process.control_state() == gneiss::host::runtime_control_state::paused;
      })) {
    return report_failure(process, 2);
  }

  // 日志由独立消费线程异步发送，暂停后仍可能收到旧进度；以暂停确认后的新统计为准。
  const auto pause_ack_sequence = process.statistics().sequence;
  if (!pump_until(process, 3s,
                  [&] { return process.statistics().sequence > pause_ack_sequence; })) {
    return report_failure(process, 3);
  }
  const auto paused_fixed_updates = process.statistics().fixed_update_count;
  const auto paused_statistics_sequence = process.statistics().sequence;
  const auto* paused_root = root_node(process);
  if (paused_root == nullptr) {
    return report_failure(process, 3);
  }
  const auto paused_edit_key =
      transform_key(*paused_root, gneiss::meta::resolve<gneiss::math::transform>()
                                      .capability<gneiss::meta::cap::object>()
                                      .find_property("scale")
                                      .id()
                                      .get());
  if (process.request_property_write(paused_edit_key, 1U,
                                     {std::array<float, 3>{1.1F, 1.1F, 1.1F}}) !=
          gneiss::error::success ||
      !wait_for_applied(process, paused_edit_key) || !pump_until(process, 3s, [&] {
        const auto* root = root_node(process);
        return root != nullptr && root->local_transform.scale[0] == 1.1F;
      })) {
    return report_failure(process, 3);
  }
  // 属性结果与场景快照独立投递；观察基线必须来自暂停后这次编辑对应的新快照。
  const auto paused_rotation = root_rotation(process);
  const auto observation_deadline = std::chrono::steady_clock::now() + 700ms;
  while (std::chrono::steady_clock::now() < observation_deadline) {
    process.update();
    std::this_thread::sleep_for(10ms);
  }
  const auto after_pause_rotation = root_rotation(process);
  if (!paused_rotation.has_value() || !after_pause_rotation.has_value() ||
      rotation_changed(*paused_rotation, *after_pause_rotation) ||
      process.statistics().sequence <= paused_statistics_sequence ||
      process.statistics().fixed_update_count != paused_fixed_updates) {
    std::fprintf(stderr, "暂停观察失败：fixed_updates=%llu->%llu rotation_changed=%d\n",
                 static_cast<unsigned long long>(paused_fixed_updates),
                 static_cast<unsigned long long>(process.statistics().fixed_update_count),
                 paused_rotation && after_pause_rotation &&
                         rotation_changed(*paused_rotation, *after_pause_rotation)
                     ? 1
                     : 0);
    return report_failure(process, 3);
  }
  const auto paused_progress = latest_progress(process, first_session);
  if (process.request_resume() != gneiss::error::success ||
      !pump_until(process, 3s,
                  [&] {
                    return process.control_state() ==
                               gneiss::host::runtime_control_state::running &&
                           latest_progress(process, first_session) > paused_progress &&
                           process.statistics().fixed_update_count > paused_fixed_updates;
                  }) ||
      !pump_until(process, 3s,
                  [&] {
                    const auto current = root_rotation(process);
                    return current.has_value() && rotation_changed(*paused_rotation, *current);
                  }) ||
      !stop_session(process)) {
    return report_failure(process, 3);
  }

  // running 只代表主循环已启动；场景提交后游戏模块才开始产生进度日志。
  if (process.start(runtime, request) != gneiss::error::success || !pump_until(process, 5s, [&] {
        return process.control_state() == gneiss::host::runtime_control_state::running &&
               process.scene_load_status().phase == gneiss::host::ipc_scene_phase::applied;
      })) {
    return report_failure(process, 4);
  }
  const auto second_session = process.console().current_session_id();
  if (second_session == first_session ||
      !pump_until(process, 3s, [&] { return latest_progress(process, second_session) >= 1U; }) ||
      process.property_edit(running_edit_key) != nullptr ||
      process.property_edit(rotation_edit_key) != nullptr ||
      process.property_edit(paused_edit_key) != nullptr || !stop_session(process)) {
    return report_failure(process, 5);
  }
  return 0;
} catch (...) {
  std::fputs("Lantern 工作流失败：未处理的测试异常\n", stderr);
  return 99;
}
