// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#ifndef GNEISS_APPS_EDITOR_IPC_EDITOR_IPC_EVENT_H_
#define GNEISS_APPS_EDITOR_IPC_EDITOR_IPC_EVENT_H_

#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/protocol/ipc_asset_protocol.hpp>
#include <gneiss/protocol/ipc_control_protocol.hpp>
#include <gneiss/protocol/ipc_inspection_protocol.hpp>
#include <gneiss/protocol/ipc_log_protocol.hpp>
#include <gneiss/protocol/ipc_property_protocol.hpp>
#include <gneiss/protocol/ipc_scene_protocol.hpp>
#include <gneiss/protocol/ipc_session_protocol.hpp>
#include <gneiss/protocol/ipc_statistics_protocol.hpp>

#include <variant>

namespace gneiss::host {

template <typename Value> struct runtime_value_event final {
  std::uint32_t request_id = 0U;
  Value value;
};

using runtime_hello_event = runtime_value_event<ipc_session_hello>;
using runtime_heartbeat_event = runtime_value_event<ipc_session_heartbeat>;
using runtime_protocol_error_event = runtime_value_event<ipc_session_error>;
using runtime_shutdown_event = runtime_value_event<ipc_session_shutdown>;
using runtime_state_event = runtime_value_event<ipc_control_state>;
using runtime_log_event = runtime_value_event<runtime_log_record>;
using runtime_inspection_event = runtime_value_event<ipc_inspection_batch>;
using runtime_statistics_event = runtime_value_event<ipc_runtime_statistics>;
using runtime_property_result_event = runtime_value_event<ipc_property_write_result>;
using runtime_asset_result_event = runtime_value_event<ipc_asset_reload_result>;
using runtime_scene_progress_event = runtime_value_event<ipc_scene_progress>;
struct runtime_ready_event final {
  std::uint32_t request_id = 0U;
};

using runtime_ipc_event =
    std::variant<runtime_hello_event, runtime_heartbeat_event, runtime_protocol_error_event,
                 runtime_shutdown_event, runtime_ready_event, runtime_state_event,
                 runtime_log_event, runtime_inspection_event, runtime_statistics_event,
                 runtime_property_result_event, runtime_asset_result_event,
                 runtime_scene_progress_event>;

[[nodiscard]] gneiss::error decode_runtime_session_event(const meta::registry_ref& registry,
                                                         const gneiss::ipc::envelope& envelope,
                                                         runtime_ipc_event& output);
[[nodiscard]] gneiss::error decode_runtime_control_event(const meta::registry_ref& registry,
                                                         const gneiss::ipc::envelope& envelope,
                                                         runtime_ipc_event& output) noexcept;
[[nodiscard]] gneiss::error decode_runtime_log_event(const meta::registry_ref& registry,
                                                     const gneiss::ipc::envelope& envelope,
                                                     runtime_ipc_event& output);
[[nodiscard]] gneiss::error decode_runtime_inspection_event(const meta::registry_ref& registry,
                                                            const gneiss::ipc::envelope& envelope,
                                                            runtime_ipc_event& output) noexcept;
[[nodiscard]] gneiss::error decode_runtime_statistics_event(const meta::registry_ref& registry,
                                                            const gneiss::ipc::envelope& envelope,
                                                            runtime_ipc_event& output) noexcept;
[[nodiscard]] gneiss::error decode_runtime_property_event(const meta::registry_ref& registry,
                                                          const gneiss::ipc::envelope& envelope,
                                                          runtime_ipc_event& output) noexcept;
[[nodiscard]] gneiss::error decode_runtime_asset_event(const meta::registry_ref& registry,
                                                       const gneiss::ipc::envelope& envelope,
                                                       runtime_ipc_event& output) noexcept;
[[nodiscard]] gneiss::error decode_runtime_scene_event(const meta::registry_ref& registry,
                                                       const gneiss::ipc::envelope& envelope,
                                                       runtime_ipc_event& output) noexcept;

} // namespace gneiss::host

#endif
