// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "runtime/runtime_process.hpp"
#include <gneiss/engine/core/base/error.hpp>

#include <gneiss/engine/platform/process/child_process.hpp>
#include "runtime/ipc/editor_ipc_event.hpp"
#include "runtime/ipc/editor_ipc_session.hpp"
#include <gneiss/protocol/ipc_asset_protocol.hpp>
#include <gneiss/protocol/ipc_statistics_protocol.hpp>
#include "runtime/runtime_log_adapter.hpp"
#include "runtime/runtime_property_adapter.hpp"
#include "runtime/runtime_scene_adapter.hpp"

#include <algorithm>
#include <chrono>
#include <deque>
#include <fstream>
#include <map>
#include <new>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace gneiss::host {

struct runtime_process::implementation final {
  gneiss::child_process process;
  std::unique_ptr<gneiss::editor::console_model> owned_console;
  gneiss::editor::console_model& console;
  explicit implementation(meta::registry_ref registry, gneiss::editor::console_model* target)
      : owned_console(target ? nullptr : std::make_unique<gneiss::editor::console_model>()),
        console(target ? *target : *owned_console), ipc_session(std::move(registry)) {}
  gneiss::editor::runtime_scene_mirror scene_mirror;
  gneiss::editor::runtime_property_edits property_edits;
  ipc_runtime_statistics statistics;
  ipc_scene_progress scene_load;
  std::uint64_t scene_revision{};
  bool scene_requested{};
  gneiss::host::runtime_log_line_decoder line_decoder;
  std::uint64_t runtime_session_id = 0U;
  bool output_finished = true;
  std::string combined_output;
  std::filesystem::path session_root;
  std::filesystem::path stop_file;
  std::filesystem::path log_file;
  std::chrono::steady_clock::time_point stop_deadline;
  bool forced_termination_reported = false;
  bool ipc_shutdown_complete = false;
  bool inspection_resync_pending = false;
  using asset_identity = std::variant<std::string, guid>;
  std::map<asset_identity, ipc_asset_type> known_assets;
  struct asset_batch final {
    std::uint64_t revision = 0U;
    ipc_asset_operation operation{ipc_asset_operation::reload};
    std::vector<ipc_asset_revision> assets;
  };
  std::deque<asset_batch> pending_asset_batches;
  std::uint64_t asset_revision_in_flight = 0U;
  runtime_asset_reload_status asset_reload;
  std::uint64_t asset_session_id = 1U;
  bool asset_resync_required = true;
  std::deque<ipc_inspection_batch> pending_inspection_input;
  editor_ipc_session ipc_session;
  runtime_control_state control_state = runtime_control_state::stopped;
  gneiss::error last_result = gneiss::error::success;

  [[nodiscard]] std::uint64_t next_asset_revision() noexcept {
    ++asset_reload.revision;
    if (asset_reload.revision == 0U) {
      asset_reload.revision = 1U;
      ++asset_session_id;
      if (asset_session_id == 0U) {
        asset_session_id = 1U;
      }
    }
    return asset_reload.revision;
  }

  static constexpr std::size_t asset_queue_limit = 1024U;
  static constexpr std::size_t asset_queue_bytes = 128U * 1024U;
  bool asset_queue_fits(std::span<const std::string> incoming) const {
    std::size_t count = incoming.size();
    std::size_t bytes{};
    for (const auto& uri : incoming) {
      if (uri.size() > asset_queue_bytes - bytes) {
        return false;
      }
      bytes += uri.size();
    }
    for (const auto& batch : pending_asset_batches) {
      count += batch.assets.size();
      for (const auto& asset : batch.assets) {
        const auto size = asset.asset_id ? 36U : asset.uri.size();
        if (size > asset_queue_bytes - bytes) {
          return false;
        }
        bytes += size;
      }
    }
    return count <= asset_queue_limit;
  }

  void queue_asset_batch(std::vector<ipc_asset_revision> assets, ipc_asset_operation operation) {
    if (assets.empty()) {
      return;
    }
    const auto revision = next_asset_revision();
    const bool render_batch = assets.front().type == ipc_asset_type::texture ||
                              assets.front().type == ipc_asset_type::render_material ||
                              assets.front().type == ipc_asset_type::static_mesh;
    if (operation == ipc_asset_operation::reload && render_batch &&
        !pending_asset_batches.empty() &&
        pending_asset_batches.back().operation == ipc_asset_operation::reload &&
        (pending_asset_batches.back().assets.front().type == ipc_asset_type::texture ||
         pending_asset_batches.back().assets.front().type == ipc_asset_type::render_material ||
         pending_asset_batches.back().assets.front().type == ipc_asset_type::static_mesh)) {
      auto& pending = pending_asset_batches.back();
      const auto texture_only = [](const auto& asset) {
        return asset.type == ipc_asset_type::texture;
      };
      if (std::ranges::all_of(assets, texture_only) &&
          std::ranges::all_of(pending.assets, texture_only) &&
          assets.size() + pending.assets.size() > 16U) {
        pending_asset_batches.push_back(
            {.revision = revision, .operation = operation, .assets = std::move(assets)});
        return;
      }
      pending.revision = revision;
      for (auto& asset : assets) {
        const auto found = std::ranges::find(pending.assets, asset.uri, &ipc_asset_revision::uri);
        if (found == pending.assets.end()) {
          pending.assets.push_back(std::move(asset));
        } else {
          found->type = asset.type;
        }
      }
      return;
    }
    pending_asset_batches.push_back(
        {.revision = revision, .operation = operation, .assets = std::move(assets)});
  }

  bool queue_asset_resync() {
    const auto textures = std::ranges::count_if(
        known_assets, [](const auto& item) { return item.second == ipc_asset_type::texture; });
    const auto mixed_render = std::ranges::any_of(known_assets, [](const auto& item) {
      return item.second == ipc_asset_type::render_material ||
             item.second == ipc_asset_type::static_mesh;
    });
    if (!mixed_render && textures > 16) {
      return false;
    }
    std::size_t bytes{};
    for (const auto& [key, type] : known_assets) {
      (void)type;
      const auto* uri = std::get_if<std::string>(&key);
      const auto size = uri ? uri->size() : 36U;
      if (size > asset_queue_bytes - bytes) {
        return false;
      }
      bytes += size;
    }
    if (known_assets.size() > asset_queue_limit) {
      return false;
    }
    pending_asset_batches.clear();
    std::vector<ipc_asset_revision> render_assets;
    std::vector<ipc_asset_revision> structural_assets;
    for (const auto& [key, type] : known_assets) {
      if (const auto* id = std::get_if<guid>(&key)) {
        structural_assets.push_back({.uri = {}, .type = type, .asset_id = *id});
        continue;
      }
      const auto& uri = std::get<std::string>(key);
      if (type == ipc_asset_type::texture || type == ipc_asset_type::render_material ||
          type == ipc_asset_type::static_mesh) {
        render_assets.push_back({.uri = uri, .type = type});
      } else {
        structural_assets.push_back({.uri = uri, .type = type});
      }
    }
    queue_asset_batch(std::move(render_assets), ipc_asset_operation::resync);
    for (auto& asset : structural_assets) {
      queue_asset_batch({std::move(asset)}, ipc_asset_operation::resync);
    }
    return true;
  }

  void append_event_unique(gneiss::host::runtime_log_record event) {
    const auto duplicate = std::ranges::any_of(console.entries(), [&](const auto& entry) {
      return entry.kind == gneiss::editor::console_entry_kind::structured &&
             entry.session_id == runtime_session_id && entry.event.sequence == event.sequence &&
             entry.event.source == event.source;
    });
    if (!duplicate) {
      (void)console.append_event(runtime_session_id, to_console_event(std::move(event)));
    }
  }

  void request_inspection_resync() {
    if (inspection_resync_pending || !ipc_session.is_authenticated()) {
      return;
    }
    if (ipc_session.request_inspection_resync() == gneiss::error::success) {
      inspection_resync_pending = true;
    }
  }

  void apply_inspection_batch(ipc_inspection_batch&& batch) {
    gneiss::editor::runtime_scene_batch converted;
    auto applied = to_runtime_scene_batch(std::move(batch), converted);
    if (applied == gneiss::error::success) {
      applied = scene_mirror.apply(converted);
    } else {
      scene_mirror.invalidate();
    }
    if (applied != gneiss::error::success) {
      last_result = applied;
      if (scene_mirror.needs_full_snapshot()) {
        request_inspection_resync();
      }
    } else if (converted.is_full && !scene_mirror.needs_full_snapshot()) {
      inspection_resync_pending = false;
    }
    if (applied == gneiss::error::success && scene_mirror.session_id() != 0U) {
      property_edits.begin_session(scene_mirror.session_id());
    }
  }

  void stop_ipc() noexcept {
    (void)ipc_session.stop();
    property_edits.disconnect();
  }

  void fail_ipc(gneiss::error operation) noexcept {
    last_result = operation;
    control_state = runtime_control_state::failed;
    property_edits.disconnect();
    if (stop_deadline == std::chrono::steady_clock::time_point{}) {
      stop_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    }
  }

  void update_ipc() {
    const auto now = std::chrono::steady_clock::now();
    std::vector<runtime_ipc_event> events;
    const auto updated = ipc_session.update(process.is_running(), events);
    if (updated != gneiss::error::success) {
      fail_ipc(updated);
      return;
    }
    for (auto& decoded_event : events) {
      if (std::holds_alternative<runtime_inspection_event>(decoded_event)) {
        constexpr std::size_t maximum_pending_inspection_frames = 256U;
        if (pending_inspection_input.size() >= maximum_pending_inspection_frames) {
          pending_inspection_input.clear();
          scene_mirror.invalidate();
          last_result = gneiss::error::not_ready;
          request_inspection_resync();
        } else {
          pending_inspection_input.push_back(
              std::move(std::get<runtime_inspection_event>(decoded_event).value));
        }
        continue;
      }
      if (const auto* value = std::get_if<runtime_statistics_event>(&decoded_event)) {
        if (value->value.session_id == scene_mirror.session_id() &&
            value->value.sequence > statistics.sequence) {
          statistics = value->value;
        }
        continue;
      }
      if (auto* value = std::get_if<runtime_property_result_event>(&decoded_event)) {
        const auto accepted =
            property_edits.accept(to_runtime_property_result(std::move(value->value)));
        if (accepted != gneiss::error::success && accepted != gneiss::error::not_found &&
            accepted != gneiss::error::invalid_state) {
          last_result = accepted;
        }
        continue;
      }
      if (const auto* value = std::get_if<runtime_scene_progress_event>(&decoded_event)) {
        if (scene_requested && (value->value.source.session != scene_load.source.session ||
                                value->value.source.revision != scene_load.source.revision))
          continue;
        if (scene_load.source.revision != 0U &&
            value->value.source.session == scene_load.source.session &&
            value->value.source.revision == scene_load.source.revision &&
            scene_phase_terminal(scene_load.phase)) {
          // 终态不可复活；同一请求只接受从清理中到完成的预算补报。
          (void)apply_scene_cleanup_update(scene_load, value->value);
          continue;
        }
        scene_load = value->value;
        if (scene_load.phase == ipc_scene_phase::applied) {
          pending_inspection_input.clear();
          scene_mirror.reset();
          property_edits.begin_session(0U);
          statistics = {};
          inspection_resync_pending = false;
          request_inspection_resync();
        }
        continue;
      }
      if (const auto* value = std::get_if<runtime_asset_result_event>(&decoded_event)) {
        if (value->value.session_id == asset_session_id &&
            value->value.revision == asset_revision_in_flight) {
          asset_reload.can_cancel = value->value.can_cancel;
          asset_reload.completed_assets = value->value.completed_assets;
          asset_reload.total_assets = value->value.total_assets;
          asset_reload.items = value->value.items;
          if (value->value.status != ipc_asset_apply_status::preparing &&
              value->value.status != ipc_asset_apply_status::uploading)
            asset_revision_in_flight = 0U;
          asset_reload.message = value->value.message;
          switch (value->value.status) {
          case ipc_asset_apply_status::preparing:
          case ipc_asset_apply_status::uploading:
            asset_reload.state = runtime_asset_reload_state::applying;
            break;
          case ipc_asset_apply_status::applied:
          case ipc_asset_apply_status::stale:
            asset_reload.state = pending_asset_batches.empty()
                                     ? runtime_asset_reload_state::applied
                                     : runtime_asset_reload_state::waiting;
            break;
          case ipc_asset_apply_status::cpu_ready:
            asset_reload.state = pending_asset_batches.empty()
                                     ? runtime_asset_reload_state::cpu_ready
                                     : runtime_asset_reload_state::waiting;
            break;
          case ipc_asset_apply_status::cancelled:
          case ipc_asset_apply_status::failed:
            asset_reload.state = runtime_asset_reload_state::failed;
            pending_asset_batches.clear();
            break;
          case ipc_asset_apply_status::restart_required:
            asset_reload.state = runtime_asset_reload_state::restart_required;
            pending_asset_batches.clear();
            break;
          }
        }
        continue;
      }
      if (const auto* state_event = std::get_if<runtime_state_event>(&decoded_event)) {
        switch (state_event->value) {
        case ipc_control_state::running:
          control_state = runtime_control_state::running;
          break;
        case ipc_control_state::paused:
          control_state = runtime_control_state::paused;
          break;
        case ipc_control_state::stopping:
          control_state = runtime_control_state::stopping;
          break;
        case ipc_control_state::loading:
        case ipc_control_state::ready:
          control_state = runtime_control_state::connecting;
          break;
        case ipc_control_state::invalid:
          fail_ipc(gneiss::error::invalid_argument);
          break;
        }
      } else if (const auto* protocol_error =
                     std::get_if<runtime_protocol_error_event>(&decoded_event)) {
        last_result = gneiss::error(protocol_error->value.code);
      } else if (auto* log_event = std::get_if<runtime_log_event>(&decoded_event)) {
        append_event_unique(std::move(log_event->value));
      } else if (std::holds_alternative<runtime_shutdown_event>(decoded_event)) {
        ipc_shutdown_complete = true;
        control_state = runtime_control_state::stopping;
      }
    }
    constexpr std::size_t inspection_apply_budget = 8U;
    for (std::size_t count = 0U;
         count < inspection_apply_budget && !pending_inspection_input.empty(); ++count) {
      apply_inspection_batch(std::move(pending_inspection_input.front()));
      pending_inspection_input.pop_front();
    }
    property_edits.expire(now, std::chrono::seconds(2));
    if (asset_resync_required) {
      if (!queue_asset_resync()) {
        asset_reload.state = runtime_asset_reload_state::failed;
        asset_reload.publish_result = gneiss::error::not_ready;
        asset_reload.message = "资产重同步超过队列预算，请重启 Runtime";
      }
      asset_resync_required = false;
    }
    if (ipc_session.is_authenticated() && ipc_session.supports_asset_reload() &&
        asset_revision_in_flight == 0U && !pending_asset_batches.empty()) {
      auto& batch = pending_asset_batches.front();
      const ipc_asset_reload_request request{
          .session_id = asset_session_id, .revision = batch.revision, .assets = batch.assets};
      const auto sent = ipc_session.send_asset_reload(request, batch.operation);
      if (sent != gneiss::error::success) {
        fail_ipc(sent);
        return;
      }
      asset_revision_in_flight = batch.revision;
      pending_asset_batches.pop_front();
      asset_reload.state = runtime_asset_reload_state::applying;
    }
  }

  void append_console_lines(std::vector<gneiss::host::runtime_log_line>& lines) {
    for (auto& line : lines) {
      gneiss::host::runtime_log_record event;
      if (!line.was_truncated && gneiss::host::parse_runtime_log_line(line.text, event) ==
                                     gneiss::host::runtime_log_parse_result::success) {
        append_event_unique(std::move(event));
      } else {
        (void)console.append_raw(runtime_session_id, line.text, line.was_truncated);
      }
    }
  }

  void consume_runtime_output() noexcept {
    std::string bytes;
    process.consume_output(bytes);
    std::vector<gneiss::host::runtime_log_line> lines;
    if (!bytes.empty() && line_decoder.append(bytes, lines) == gneiss::error::success) {
      append_console_lines(lines);
    }
  }

  void finish_runtime_output() noexcept {
    if (output_finished) {
      return;
    }
    consume_runtime_output();
    std::vector<gneiss::host::runtime_log_line> lines;
    if (line_decoder.finish(lines) == gneiss::error::success) {
      append_console_lines(lines);
    }
    output_finished = true;
  }

  void clean_stop_file() noexcept {
    std::error_code error;
    std::filesystem::remove(stop_file, error);
  }

  void discard_session() noexcept {
    std::error_code error;
    std::filesystem::remove_all(session_root, error);
  }
};

runtime_process::runtime_process(meta::registry_ref registry,
                                 gneiss::editor::console_model* console)
    : implementation_(std::make_unique<implementation>(std::move(registry), console)) {}

runtime_process::~runtime_process() {
  if (!implementation_) {
    return;
  }

  update();
  if (is_running()) {
    (void)request_stop();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (is_running() && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      update();
    }
    if (is_running()) {
      (void)implementation_->process.terminate();
    }
  }
  implementation_->clean_stop_file();
  implementation_->stop_ipc();
}

gneiss::error runtime_process::start(const std::filesystem::path& executable,
                                     const gneiss::editor::runtime_launch_request& request) {
  if (!implementation_ || is_busy() || executable.empty() || request.project_root.empty()) {
    return gneiss::error::invalid_state;
  }
  try {
    std::error_code error;
    if (!std::filesystem::is_directory(request.project_root, error) || error) {
      return gneiss::error::not_found;
    }
    implementation_->clean_stop_file();
    implementation_->process.clear_output();
    implementation_->line_decoder.reset();
    implementation_->combined_output.clear();
    implementation_->stop_deadline = {};
    implementation_->forced_termination_reported = false;
    implementation_->ipc_shutdown_complete = false;
    implementation_->inspection_resync_pending = false;
    implementation_->asset_resync_required = true;
    implementation_->asset_revision_in_flight = 0U;
    if (!implementation_->known_assets.empty()) {
      implementation_->asset_reload.state = runtime_asset_reload_state::waiting;
      implementation_->asset_reload.message = "等待 Runtime 全量同步资产修订";
    }
    implementation_->pending_inspection_input.clear();
    implementation_->scene_mirror.reset();
    implementation_->scene_load = {};
    implementation_->scene_requested = false;
    implementation_->property_edits.begin_session(0U);
    implementation_->statistics = {};
    implementation_->control_state = runtime_control_state::connecting;
    const auto serial = std::chrono::steady_clock::now().time_since_epoch().count();
    implementation_->session_root = std::filesystem::temp_directory_path() / "Gneiss" /
                                    ("editor-runtime-" + std::to_string(serial));
    std::filesystem::create_directories(implementation_->session_root, error);
    if (error) {
      return gneiss::error::io;
    }
    implementation_->stop_file = implementation_->session_root / "stop.signal";
    implementation_->log_file = implementation_->session_root / "runtime.log";
    auto started = implementation_->ipc_session.start();
    if (started != gneiss::error::success) {
      implementation_->control_state = runtime_control_state::failed;
      implementation_->discard_session();
      return started;
    }
    const auto endpoint = implementation_->ipc_session.endpoint();
    gneiss::child_process_start_info info;
    info.executable = executable;
    info.arguments = {"--project",     request.project_root,
                      "--stop-file",   implementation_->stop_file,
                      "--log-file",    implementation_->log_file,
                      "--ipc-address", endpoint.address,
                      "--ipc-port",    std::to_string(endpoint.port),
                      "--ipc-token",   implementation_->ipc_session.token()};
    started = implementation_->process.start(info);
    implementation_->last_result = started;
    if (started != gneiss::error::success) {
      implementation_->stop_ipc();
      implementation_->control_state = runtime_control_state::failed;
      implementation_->discard_session();
    } else {
      implementation_->runtime_session_id = implementation_->console.begin_session();
      implementation_->output_finished = false;
    }
    return started;
  } catch (const std::filesystem::filesystem_error&) {
    return gneiss::error::io;
  }
}

gneiss::error runtime_process::request_stop() {
  if (!implementation_) {
    return gneiss::error::not_ready;
  }

  if (!is_running()) {
    return gneiss::error::not_ready;
  }
  // 通知失败也必须让所属线程的 update 在截止后收尾，不能把退出等待留给析构。
  if (implementation_->stop_deadline == std::chrono::steady_clock::time_point{})
    implementation_->stop_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  if (implementation_->ipc_session.is_authenticated()) {
    const auto operation = implementation_->ipc_session.request_stop();
    if (operation == gneiss::error::success) {
      implementation_->control_state = runtime_control_state::stopping;
      return gneiss::error::success;
    }
  }
  try {
    std::ofstream signal(implementation_->stop_file, std::ios::binary | std::ios::trunc);
    signal.flush();
    if (!signal) {
      return gneiss::error::io;
    }
    return gneiss::error::success;
  } catch (const std::filesystem::filesystem_error&) {
    return gneiss::error::io;
  }
}

gneiss::error runtime_process::request_pause() {
  if (!implementation_ || !implementation_->ipc_session.is_authenticated() ||
      implementation_->control_state != runtime_control_state::running) {
    return gneiss::error::not_ready;
  }
  return implementation_->ipc_session.request_pause();
}

gneiss::error runtime_process::request_resume() {
  if (!implementation_ || !implementation_->ipc_session.is_authenticated() ||
      implementation_->control_state != runtime_control_state::paused) {
    return gneiss::error::not_ready;
  }
  return implementation_->ipc_session.request_resume();
}

gneiss::error runtime_process::request_property_write(gneiss::editor::runtime_property_key key,
                                                      std::uint64_t expected_revision,
                                                      gneiss::value value) {
  if (!implementation_ || !implementation_->ipc_session.is_authenticated() ||
      !implementation_->ipc_session.supports_property_editing() ||
      (implementation_->control_state != runtime_control_state::running &&
       implementation_->control_state != runtime_control_state::paused)) {
    return gneiss::error::not_ready;
  }
  gneiss::editor::runtime_property_write command;
  auto operation =
      implementation_->property_edits.prepare(std::move(key), expected_revision, std::move(value),
                                              std::chrono::steady_clock::now(), command);
  if (operation != gneiss::error::success) {
    return operation;
  }
  operation =
      implementation_->ipc_session.send_property_write(to_ipc_property_write(std::move(command)));
  if (operation != gneiss::error::success) {
    implementation_->fail_ipc(operation);
  }
  return operation;
}

gneiss::error runtime_process::publish_asset_revision(std::span<const std::string> output_uris) {
  if (!implementation_) {
    return gneiss::error::invalid_argument;
  }
  const auto publish = [&]() -> gneiss::error {
    if (output_uris.empty()) {
      return gneiss::error::invalid_argument;
    }
    if (!implementation_->asset_queue_fits(output_uris)) {
      return gneiss::error::not_ready;
    }
    {
      std::vector<ipc_asset_revision> render_assets;
      std::vector<ipc_asset_revision> structural_assets;
      for (const auto& uri : output_uris) {
        std::optional<ipc_asset_type> type;
        if (uri.ends_with(".texture.json")) {
          type = ipc_asset_type::texture;
        } else if (uri.ends_with(".material.json")) {
          type = ipc_asset_type::render_material;
        } else if (uri.ends_with(".gneiss-mesh") || uri.ends_with(".mesh.json")) {
          type = ipc_asset_type::static_mesh;
        } else if (uri.ends_with(".scene.json")) {
          type = ipc_asset_type::scene;
        } else if (uri.ends_with(".prefab.json")) {
          type = ipc_asset_type::prefab;
        }
        if (type) {
          auto& destination = *type == ipc_asset_type::scene || *type == ipc_asset_type::prefab
                                  ? structural_assets
                                  : render_assets;
          destination.push_back({.uri = uri, .type = *type});
        }
      }
      if (render_assets.empty() && structural_assets.empty()) {
        return gneiss::error::unsupported;
      }
      if (render_assets.size() > 16U && std::ranges::all_of(render_assets, [](const auto& asset) {
            return asset.type == ipc_asset_type::texture;
          })) {
        return gneiss::error::invalid_argument;
      }
      for (const auto& asset : render_assets) {
        implementation_->known_assets.insert_or_assign(asset.uri, asset.type);
      }
      for (const auto& asset : structural_assets) {
        implementation_->known_assets.insert_or_assign(asset.uri, asset.type);
      }
      implementation_->queue_asset_batch(std::move(render_assets), ipc_asset_operation::reload);
      for (auto& asset : structural_assets) {
        implementation_->queue_asset_batch({std::move(asset)}, ipc_asset_operation::reload);
      }
      implementation_->asset_reload.state = runtime_asset_reload_state::waiting;
      implementation_->asset_reload.message = "等待 Runtime 应用资产修订";
      return gneiss::error::success;
    }
  };
  const auto operation = publish();
  implementation_->asset_reload.publish_result = operation;
  return operation;
}

error runtime_process::publish_material_revision(guid id) {
  if (!implementation_)
    return error::invalid_argument;
  if (!id)
    return implementation_->asset_reload.publish_result = error::invalid_argument;
  const auto key = id.string();
  auto& state = *implementation_;
  if (!state.asset_queue_fits(std::span{&key, 1U}))
    return state.asset_reload.publish_result = error::not_ready;
  state.known_assets.insert_or_assign(id, ipc_asset_type::material);
  state.queue_asset_batch({{.uri = {}, .type = ipc_asset_type::material, .asset_id = id}},
                          ipc_asset_operation::reload);
  state.asset_reload.state = runtime_asset_reload_state::waiting;
  state.asset_reload.message = "等待 Runtime 发布材质 CPU 版本";
  return state.asset_reload.publish_result = error::success;
}
bool runtime_process::supports_scene_loading() const noexcept {
  return implementation_ && implementation_->ipc_session.is_authenticated() &&
         implementation_->ipc_session.supports_scene_loading();
}
const ipc_scene_progress& runtime_process::scene_load_status() const noexcept {
  return implementation_->scene_load;
}
gneiss::error runtime_process::load_scene(std::string_view uri) {
  if (!supports_scene_loading())
    return gneiss::error::not_ready;
  auto& state = *implementation_;
  if (state.scene_load.budget && state.scene_load.budget->cleanup_pending)
    return gneiss::error::not_ready;
  if (state.scene_load.source.revision != 0U && !scene_phase_terminal(state.scene_load.phase))
    return gneiss::error::not_ready;
  ipc_scene_request source{1U, ++state.scene_revision, std::string(uri)};
  const auto sent = state.ipc_session.send_scene_load(source);
  if (sent != gneiss::error::success)
    return sent;
  state.scene_load = {
      .source = std::move(source), .can_cancel = true, .message = "等待 Runtime 接受场景切换"};
  state.scene_requested = true;
  return gneiss::error::success;
}
gneiss::error runtime_process::cancel_scene_load() noexcept {
  if (!implementation_ || !implementation_->scene_load.can_cancel)
    return gneiss::error::not_ready;
  const auto result =
      implementation_->ipc_session.send_scene_cancel(implementation_->scene_load.source);
  if (result == gneiss::error::success)
    implementation_->scene_load.can_cancel = false;
  return result;
}
gneiss::error runtime_process::retry_scene_load() noexcept {
  if (!implementation_ || (implementation_->scene_load.phase != ipc_scene_phase::failed &&
                           implementation_->scene_load.phase != ipc_scene_phase::cancelled))
    return gneiss::error::not_ready;
  return load_scene(implementation_->scene_load.source.uri);
}

gneiss::error runtime_process::cancel_asset_reload() noexcept {
  if (!implementation_ || !implementation_->asset_reload.can_cancel ||
      implementation_->asset_revision_in_flight == 0U)
    return gneiss::error::not_ready;
  const auto result = implementation_->ipc_session.send_asset_cancel(
      implementation_->asset_session_id, implementation_->asset_revision_in_flight);
  if (result == gneiss::error::success) {
    implementation_->asset_reload.can_cancel = false;
    implementation_->asset_reload.message = "取消已请求，等待 Runtime 确认";
  }
  return result;
}

gneiss::error runtime_process::retry_asset_reload() {
  if (!implementation_ ||
      implementation_->asset_reload.state != runtime_asset_reload_state::failed ||
      implementation_->asset_revision_in_flight != 0U || implementation_->known_assets.empty() ||
      !implementation_->ipc_session.is_authenticated() ||
      (implementation_->control_state != runtime_control_state::running &&
       implementation_->control_state != runtime_control_state::paused)) {
    return gneiss::error::not_ready;
  }
  try {
    if (!implementation_->queue_asset_resync()) {
      return gneiss::error::not_ready;
    }
    implementation_->asset_reload.message = "等待 Runtime 重新同步资产";
    implementation_->asset_reload.state = runtime_asset_reload_state::waiting;
    return gneiss::error::success;
  } catch (...) {
    implementation_->pending_asset_batches.clear();
    throw;
  }
}

void runtime_process::update() {
  if (!implementation_) {
    return;
  }

  implementation_->process.update();
  implementation_->update_ipc();
  implementation_->consume_runtime_output();
  if (!implementation_->process.output().empty()) {
    const auto marker = implementation_->combined_output.find("[Runtime]\n");
    if (marker == std::string::npos) {
      implementation_->combined_output += "[Runtime]\n";
    }
    const auto prefix_length = implementation_->combined_output.find("[Runtime]\n") + 10U;
    implementation_->combined_output.resize(prefix_length);
    implementation_->combined_output += implementation_->process.output();
  }
  if (!implementation_->process.is_running()) {
    implementation_->finish_runtime_output();
    implementation_->stop_deadline = {};
    implementation_->stop_ipc();
    if (implementation_->control_state != runtime_control_state::failed) {
      implementation_->control_state = implementation_->process.exit_code() == 0
                                           ? runtime_control_state::stopped
                                           : runtime_control_state::failed;
    }
    return;
  }
  if (implementation_->stop_deadline != std::chrono::steady_clock::time_point{} &&
      std::chrono::steady_clock::now() >= implementation_->stop_deadline) {
    if (!implementation_->forced_termination_reported) {
      implementation_->forced_termination_reported = true;
      implementation_->process.append_output("\n[Editor] Runtime 未在 2 秒内退出，已强制终止。\n");
    }
    (void)implementation_->process.terminate();
  }
}

bool runtime_process::is_running() const noexcept {
  return implementation_ && implementation_->process.is_running();
}

bool runtime_process::is_busy() const noexcept { return is_running(); }
runtime_control_state runtime_process::control_state() const noexcept {
  return implementation_ ? implementation_->control_state : runtime_control_state::failed;
}
bool runtime_process::received_shutdown_complete() const noexcept {
  return implementation_ && implementation_->ipc_shutdown_complete;
}
bool runtime_process::has_started() const noexcept {
  return implementation_ && implementation_->process.has_started();
}
int runtime_process::exit_code() const noexcept {
  return implementation_ ? implementation_->process.exit_code() : -1;
}
const std::string& runtime_process::output() const noexcept {
  return implementation_->combined_output;
}
const gneiss::editor::console_model& runtime_process::console() const noexcept {
  return implementation_->console;
}
const gneiss::editor::runtime_scene_mirror& runtime_process::scene_mirror() const noexcept {
  static const gneiss::editor::runtime_scene_mirror empty;
  return implementation_ ? implementation_->scene_mirror : empty;
}
const ipc_runtime_statistics& runtime_process::statistics() const noexcept {
  static const ipc_runtime_statistics empty;
  return implementation_ ? implementation_->statistics : empty;
}
const gneiss::editor::runtime_property_edit*
runtime_process::property_edit(const gneiss::editor::runtime_property_key& key) const noexcept {
  return implementation_ ? implementation_->property_edits.find(key) : nullptr;
}
bool runtime_process::supports_property_editing() const noexcept {
  return implementation_ && implementation_->ipc_session.supports_property_editing();
}
const runtime_asset_reload_status& runtime_process::asset_reload_status() const noexcept {
  static const runtime_asset_reload_status empty;
  return implementation_ ? implementation_->asset_reload : empty;
}
const std::filesystem::path& runtime_process::log_file() const noexcept {
  return implementation_->log_file;
}
gneiss::error runtime_process::last_result() const noexcept {
  return implementation_ ? implementation_->last_result : gneiss::error::invalid_state;
}
void runtime_process::clear_output() noexcept {
  if (implementation_) {
    implementation_->process.clear_output();
    implementation_->combined_output.clear();
    implementation_->console.clear();
  }
}

} // namespace gneiss::host
