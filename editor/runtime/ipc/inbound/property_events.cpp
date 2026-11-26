// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "runtime/ipc/editor_ipc_event.hpp"
#include <gneiss/engine/core/base/error.hpp>

namespace gneiss::host {

gneiss::error decode_runtime_property_event(const meta::registry_ref& registry,
                                            const gneiss::ipc::envelope& envelope,
                                            runtime_ipc_event& output) noexcept {
  auto decoded = protocol::decode(registry, property_result, envelope);
  if (!decoded)
    return decoded.error().error;
  decoded->command_id = envelope.request_id;
  output = runtime_property_result_event{envelope.request_id, std::move(*decoded)};
  return error::success;
}

} // namespace gneiss::host
