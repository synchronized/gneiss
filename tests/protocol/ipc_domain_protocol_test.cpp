// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../support/protocol_registry.hpp"
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/resource/scene/game_object_description.hpp>
#include <gneiss/protocol/ipc_inspection_protocol.hpp>
#include <gneiss/protocol/ipc_log_protocol.hpp>
#include <gneiss/protocol/ipc_property_protocol.hpp>
#include <gneiss/protocol/ipc_statistics_protocol.hpp>

#include <array>
#include <gneiss/protocol/payload.hpp>
#include <string>

using namespace gneiss::host;

using gneiss::test_support::protocol_registry;

namespace {

[[nodiscard]] gneiss::guid test_type_id() noexcept {
  gneiss::guid::byte_array bytes{};
  for (std::uint8_t index = 0U; index < 16U; ++index) {
    bytes[index] = static_cast<std::uint8_t>(index + 1U);
  }
  return gneiss::guid::from_bytes(bytes);
}

[[nodiscard]] bool test_log_and_statistics() {
  gneiss::ipc::envelope envelope;
  runtime_log_record record{.severity = 3,
                            .sequence = 4,
                            .timestamp_ns = 5,
                            .thread_id = 6,
                            .context = 7,
                            .source = "runtime",
                            .category = "scene",
                            .message = "运行中\n多行\t测试",
                            .operation = gneiss::error::invalid_argument};
  auto encoded_log = gneiss::protocol::encode(protocol_registry(), log_record, record);
  if (!encoded_log)
    return false;
  auto decoded_log = gneiss::protocol::decode(protocol_registry(), log_record, *encoded_log);
  if (!decoded_log || decoded_log->message != record.message || decoded_log->sequence != 4 ||
      decoded_log->timestamp_ns != 5 || decoded_log->thread_id != 6 || decoded_log->context != 7 ||
      decoded_log->severity != 3 || decoded_log->source != record.source ||
      decoded_log->category != record.category || decoded_log->operation != record.operation)
    return false;
  auto invalid = *encoded_log;
  invalid.request_id = 1;
  if (gneiss::protocol::decode(protocol_registry(), log_record, invalid))
    return false;
  invalid = *encoded_log;
  invalid.payload = {'{', '}'};
  if (gneiss::protocol::decode(protocol_registry(), log_record, invalid))
    return false;
  invalid.payload.resize(16385);
  if (gneiss::protocol::decode(protocol_registry(), log_record, invalid))
    return false;
  record.version = 99;
  if (gneiss::protocol::encode(protocol_registry(), log_record, record))
    return false;
  record.version = 2;
  record.message.assign(16385, 'x');
  if (gneiss::protocol::encode(protocol_registry(), log_record, record))
    return false;
  const gneiss::host::ipc_runtime_statistics statistics{.session_id = 2U,
                                                        .sequence = 3U,
                                                        .frame_index = 4U,
                                                        .frame_delta_ns = 5U,
                                                        .scene_node_count = 7U,
                                                        .entity_count = 8U,
                                                        .ipc_pending_writes = 9U,
                                                        .ipc_dropped_events = 10U};
  auto encoded_statistics =
      gneiss::protocol::encode(protocol_registry(), statistics_snapshot, statistics);
  if (!encoded_statistics)
    return false;
  auto decoded =
      gneiss::protocol::decode(protocol_registry(), statistics_snapshot, *encoded_statistics);
  return decoded && decoded->session_id == statistics.session_id &&
         decoded->sequence == statistics.sequence &&
         decoded->frame_index == statistics.frame_index &&
         decoded->frame_delta_ns == statistics.frame_delta_ns &&
         decoded->scene_node_count == statistics.scene_node_count &&
         decoded->entity_count == statistics.entity_count &&
         decoded->ipc_pending_writes == statistics.ipc_pending_writes &&
         decoded->ipc_dropped_events == statistics.ipc_dropped_events;
}

[[nodiscard]] bool test_inspection() {
  ipc_inspection_batch batch{.stamp = {3, 4}, .changes = {}};
  auto empty = encode_inspection_snapshot(protocol_registry(), batch);
  if (!empty || empty->size() != 1)
    return false;
  for (std::uint64_t i = 1; i <= 12; ++i) {
    auto& change = batch.changes.emplace_back();
    change.id = change.node.id = {i, 1};
    change.node.name.assign(12000, 'x');
  }
  auto frames = encode_inspection_snapshot(protocol_registry(), batch);
  if (!frames || frames->size() < 2)
    return false;
  std::size_t count = 0;
  for (std::size_t i = 0; i < frames->size(); ++i) {
    auto decoded = gneiss::protocol::decode(protocol_registry(), inspection_snapshot, (*frames)[i]);
    if (!decoded || (*frames)[i].payload.size() > 65536 || decoded->chunk_index != i ||
        decoded->chunk_count != frames->size())
      return false;
    for (const auto& change : decoded->changes)
      if (change.id.value != ++count)
        return false;
  }
  if (count != batch.changes.size())
    return false;
  // 两个重复对象落入不同分片时，也必须在完整批次阶段拒绝。
  batch.changes.back().id = batch.changes.back().node.id = batch.changes.front().id;
  auto invalid = encode_inspection_snapshot(protocol_registry(), batch);
  if (invalid || invalid.error().error != gneiss::error::invalid_argument ||
      invalid.error().message.empty())
    return false;
  batch.changes.resize(1);
  batch.changes.front().type = ipc_inspection_change_type::remove;
  batch.changes.front().node.name.assign(70000, 'x');
  auto oversized = encode_inspection_snapshot(protocol_registry(), batch);
  if (oversized || oversized.error().error != gneiss::error::invalid_argument ||
      oversized.error().message.empty())
    return false;
  batch.changes.clear();
  batch.chunk_index = 1;
  batch.chunk_count = 2;
  if (encode_inspection_snapshot(protocol_registry(), batch))
    return false;
  gneiss::ipc::envelope resync;
  return encode_ipc_inspection_resync(9U, resync) == gneiss::error::success &&
         decode_ipc_inspection_resync(resync) == gneiss::error::success && resync.request_id == 9;
}

[[nodiscard]] bool test_inspection_guid_boundary() {
  using gneiss::guid;
  const auto id = *guid::parse("abcdef01-2345-4678-9abc-def012345678");
  ipc_inspection_batch batch{.stamp = {1U, 1U}, .is_full = true, .changes = {}};
  auto& change = batch.changes.emplace_back();
  change.id = change.node.id = {1U, 1U};
  change.node.uuid = id;
  const gneiss::camera_description camera{{1.0F, 0.25F, 500.0F}, true};
  change.node.components.set(camera);
  std::vector<std::uint8_t> bytes;
  ipc_inspection_batch decoded;
  if (encode_ipc_inspection_batch(protocol_registry(), batch, bytes).failed() ||
      decode_ipc_inspection_batch(protocol_registry(), bytes, decoded).failed() ||
      decoded.changes.size() != 1U || decoded.changes[0].node.uuid != id ||
      decoded.changes[0].node.prefab_instance_uuid)
    return false;
  const auto* restored_camera =
      decoded.changes[0].node.components.get<gneiss::camera_description>();
  if (!restored_camera || restored_camera->uuid != camera.uuid ||
      restored_camera->settings.fov != camera.settings.fov ||
      restored_camera->settings.near_plane != camera.settings.near_plane ||
      restored_camera->settings.far_plane != camera.settings.far_plane ||
      !restored_camera->is_primary)
    return false;
  const std::string text(bytes.begin(), bytes.end());
  if (text.find(id.string()) == std::string::npos)
    return false;
  for (const auto malformed : {"invalid"}) {
    auto broken = text;
    broken.replace(broken.find(id.string()), 36U, malformed);
    std::vector<std::uint8_t> payload(broken.begin(), broken.end());
    if (decode_ipc_inspection_batch(protocol_registry(), payload, decoded).ok() ||
        decoded.changes[0].node.uuid != id)
      return false;
  }
  batch.changes[0].node.prefab_instance_uuid = id;
  batch.changes[0].node.prefab_source_node_uuid = id;
  if (encode_ipc_inspection_batch(protocol_registry(), batch, bytes).failed() ||
      decode_ipc_inspection_batch(protocol_registry(), bytes, decoded).failed() ||
      decoded.changes[0].node.prefab_source_node_uuid != id)
    return false;
  batch.changes[0].node.prefab_instance_uuid = {};
  if (encode_ipc_inspection_batch(protocol_registry(), batch, bytes).ok())
    return false;
  batch.changes[0].node.uuid = {};
  return encode_ipc_inspection_batch(protocol_registry(), batch, bytes).failed();
}

[[nodiscard]] bool test_property_request_and_response() {
  const gneiss::host::ipc_property_write command{
      .session_id = 9U,
      .command_id = 21U,
      .object = {.value = 5U, .generation = 2U},
      .type_id = test_type_id(),
      .field_id = 7U,
      .expected_revision = 11U,
      .value = {gneiss::math::vector3{1.0F, 2.0F, 3.0F}}};
  auto envelope = gneiss::protocol::encode(protocol_registry(), property_write, command, 21U);
  if (!envelope)
    return false;
  auto decoded_command = gneiss::protocol::decode(protocol_registry(), property_write, *envelope);
  if (!decoded_command || decoded_command->command_id != 0 || envelope->request_id != 21U)
    return false;
  const gneiss::host::ipc_property_write_result response{
      .session_id = 9U,
      .command_id = 21U,
      .code = 0,
      .revision = 12U,
      .message = "已应用",
      .canonical_value = {gneiss::math::vector3{1.0F, 2.0F, 3.0F}}};
  auto result = gneiss::protocol::encode(protocol_registry(), property_result, response, 21U);
  if (!result)
    return false;
  auto decoded = gneiss::protocol::decode(protocol_registry(), property_result, *result);
  return decoded && decoded->revision == response.revision && result->request_id == 21U;
}

[[nodiscard]] bool test_reflected_statistics() {
  ipc_runtime_statistics original{1, 2, 3, 4, 5, 6, 7, 8};
  auto bytes = gneiss::protocol::encode_payload(protocol_registry(), original, 65536);
  if (!bytes || gneiss::protocol::encode_payload(protocol_registry(), original, 1))
    return false;
  if (gneiss::protocol::decode_payload<ipc_runtime_statistics>(protocol_registry(), *bytes,
                                                               bytes->size() - 1))
    return false;
  for (const std::string& text :
       {std::string("{}"), std::string("{"), std::string(R"({"session_id":-1})")}) {
    const auto input = std::span{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    auto result =
        gneiss::protocol::decode_payload<ipc_runtime_statistics>(protocol_registry(), input, 65536);
    if (result || result.error().message.empty())
      return false;
    auto envelope = gneiss::protocol::encode(protocol_registry(), statistics_snapshot, original);
    if (!envelope)
      return false;
    envelope->payload.assign(input.begin(), input.end());
    if (gneiss::protocol::decode(protocol_registry(), statistics_snapshot, *envelope))
      return false;
  }
  auto invalid = original;
  invalid.session_id = 0;
  auto encoded_invalid = gneiss::protocol::encode_payload(protocol_registry(), invalid, 65536);
  auto envelope = gneiss::protocol::encode(protocol_registry(), statistics_snapshot, original);
  if (!encoded_invalid || !envelope ||
      gneiss::protocol::encode(protocol_registry(), statistics_snapshot, invalid))
    return false;
  envelope->payload = std::move(*encoded_invalid);
  if (gneiss::protocol::decode(protocol_registry(), statistics_snapshot, *envelope))
    return false;
  envelope->payload.resize(65537);
  return !gneiss::protocol::decode(protocol_registry(), statistics_snapshot, *envelope);
}

[[nodiscard]] bool test_rules_and_rejections() {
  gneiss::ipc::envelope envelope;
  gneiss::host::ipc_property_write command;
  command.session_id = 1U;
  command.command_id = 2U;
  return !gneiss::protocol::encode(protocol_registry(), property_write, command, 3U) &&
         gneiss::host::encode_ipc_inspection_resync(0U, envelope) ==
             gneiss::error::invalid_argument &&
         gneiss::host::ipc_log_operations().size() == 1U &&
         gneiss::host::ipc_inspection_operations().size() == 2U &&
         gneiss::host::ipc_statistics_operations().size() == 1U &&
         gneiss::host::ipc_property_operations().size() == 1U;
}

} // namespace

int main() {
  try {
    return test_reflected_statistics() && test_log_and_statistics() && test_inspection() &&
                   test_inspection_guid_boundary() && test_property_request_and_response() &&
                   test_rules_and_rejections()
               ? 0
               : 1;
  } catch (...) {
    return 1;
  }
}
