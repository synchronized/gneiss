// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../support/protocol_registry.hpp"
#include "ipc/runtime_ipc_session.hpp"
#include <gneiss/engine/core/base/error.hpp>

#include <gneiss/protocol/ipc_control_protocol.hpp>
#include <gneiss/protocol/ipc_inspection_protocol.hpp>
#include <gneiss/protocol/ipc_log_protocol.hpp>
#include <gneiss/protocol/ipc_property_protocol.hpp>
#include <gneiss/protocol/ipc_session_protocol.hpp>

#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

using namespace gneiss::host;

using gneiss::test_support::protocol_registry;

namespace {

using namespace std::chrono_literals;

bool poll_envelope(gneiss::ipc::transport& transport, gneiss::ipc::envelope& output) {
  std::vector<gneiss::ipc::transport_event> events;
  // 每次只取一条，避免返回首个 Envelope 时丢弃同批次中的 Ready 或属性响应。
  (void)transport.drain_events(events, 1U);
  for (auto& event : events) {
    if (event.type == gneiss::ipc::transport_event_type::envelope_received) {
      output = std::move(event.envelope);
      return true;
    }
  }
  return false;
}

bool send_control(gneiss::ipc::transport& transport, gneiss::host::ipc_control_operation operation,
                  std::uint32_t request_id) {
  gneiss::ipc::envelope envelope;
  return gneiss::host::encode_ipc_control_request(operation, request_id, envelope) ==
             gneiss::error::success &&
         transport.send(envelope) == gneiss::error::success;
}

bool wait_for_action(gneiss::host::runtime_ipc_session& session,
                     gneiss::host::runtime_ipc_actions& actions,
                     bool gneiss::host::runtime_ipc_actions::* member) {
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (std::chrono::steady_clock::now() < deadline) {
    if (session.pump(std::chrono::steady_clock::now(), actions) != gneiss::error::success) {
      return false;
    }
    if (actions.*member) {
      return true;
    }
    std::this_thread::sleep_for(1ms);
  }
  return false;
}

bool complete_handshake(gneiss::ipc::transport& server, gneiss::host::runtime_ipc_session& session,
                        std::span<const gneiss::protocol::domain_capability> supported =
                            gneiss::host::ipc_v2_domain_capabilities()) {
  gneiss::host::runtime_ipc_actions actions;
  gneiss::ipc::envelope hello;
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (std::chrono::steady_clock::now() < deadline && !poll_envelope(server, hello)) {
    if (session.pump(std::chrono::steady_clock::now(), actions) != gneiss::error::success) {
      return false;
    }
    std::this_thread::sleep_for(1ms);
  }
  auto request = gneiss::protocol::decode(protocol_registry(), gneiss::host::session_hello, hello);
  gneiss::host::ipc_session_hello acknowledgment_message;
  if (!request || gneiss::host::negotiate_ipc_session_hello(*request, "secret", supported,
                                                            acknowledgment_message)
                      .failed())
    return false;
  auto acknowledgment =
      gneiss::protocol::encode(protocol_registry(), gneiss::host::session_accepted,
                               acknowledgment_message, hello.request_id);
  if (!acknowledgment || server.send(*acknowledgment).failed())
    return false;
  const auto authenticated_deadline = std::chrono::steady_clock::now() + 3s;
  while (std::chrono::steady_clock::now() < authenticated_deadline) {
    if (session.pump(std::chrono::steady_clock::now(), actions) != gneiss::error::success) {
      return false;
    }
    if (session.state() == gneiss::host::runtime_ipc_state::running) {
      return true;
    }
    std::this_thread::sleep_for(1ms);
  }
  return false;
}

bool test_property_write_round_trip() {
  gneiss::ipc::transport server;
  if (server.start_server() != gneiss::error::success) {
    return false;
  }
  gneiss::host::runtime_ipc_session session(
      gneiss::test_support::make_protocol_registry(),
      {{"127.0.0.1", server.endpoint().port}, "secret", 3s, 3s});
  const auto supported = gneiss::host::ipc_v2_domain_capabilities();
  if (session.start(std::chrono::steady_clock::now()) != gneiss::error::success ||
      session.notify_running() != gneiss::error::success ||
      !complete_handshake(server, session, supported)) {
    return false;
  }

  gneiss::host::ipc_property_write command{.session_id = 7U,
                                           .command_id = 11U,
                                           .object = {2U, 3U},
                                           .type_id = gneiss::guid::from_bytes({1U}),
                                           .field_id = 4U,
                                           .expected_revision = 1U,
                                           .value = {gneiss::math::vector3{1.0F, 2.0F, 3.0F}}};
  auto encoded =
      gneiss::protocol::encode(protocol_registry(), gneiss::host::property_write, command, 11U);
  if (!encoded || server.send(*encoded).failed())
    return false;
  gneiss::ipc::envelope frame;
  gneiss::host::runtime_ipc_actions actions;
  const auto command_deadline = std::chrono::steady_clock::now() + 3s;
  while (std::chrono::steady_clock::now() < command_deadline && actions.property_writes.empty()) {
    if (session.pump(std::chrono::steady_clock::now(), actions) != gneiss::error::success) {
      return false;
    }
    std::this_thread::sleep_for(1ms);
  }
  if (actions.property_writes.size() != 1U ||
      actions.property_writes.front().command_id != command.command_id) {
    return false;
  }

  const gneiss::host::ipc_property_write_result response{.session_id = 7U,
                                                         .command_id = 11U,
                                                         .code = gneiss::error::success.code(),
                                                         .revision = 2U,
                                                         .message = "属性已应用",
                                                         .canonical_value = command.value};
  if (session.notify_property_write_result(response) != gneiss::error::success) {
    return false;
  }
  const auto response_deadline = std::chrono::steady_clock::now() + 3s;
  while (std::chrono::steady_clock::now() < response_deadline) {
    if (poll_envelope(server, frame)) {
      auto decoded =
          gneiss::protocol::decode(protocol_registry(), gneiss::host::property_result, frame);
      if (decoded && frame.request_id == 11U && decoded->revision == 2U) {
        return session.stop() == gneiss::error::success && server.stop() == gneiss::error::success;
      }
    }
    std::this_thread::sleep_for(1ms);
  }
  return false;
}

bool test_property_flood_does_not_block_stop() {
  gneiss::ipc::transport server;
  if (server.start_server() != gneiss::error::success) {
    return false;
  }
  gneiss::host::runtime_ipc_session session(
      gneiss::test_support::make_protocol_registry(),
      {{"127.0.0.1", server.endpoint().port}, "secret", 3s, 3s});
  const auto supported = gneiss::host::ipc_v2_domain_capabilities();
  if (session.start(std::chrono::steady_clock::now()) != gneiss::error::success ||
      session.notify_running() != gneiss::error::success ||
      !complete_handshake(server, session, supported)) {
    return false;
  }
  for (std::uint64_t index = 1U; index <= 40U; ++index) {
    const gneiss::host::ipc_property_write command{.session_id = 7U,
                                                   .command_id = index,
                                                   .object = {index, 1U},
                                                   .type_id = gneiss::guid::from_bytes({1U}),
                                                   .field_id = 4U,
                                                   .expected_revision = 1U,
                                                   .value = {true}};
    auto frame = gneiss::protocol::encode(protocol_registry(), gneiss::host::property_write,
                                          command, static_cast<std::uint32_t>(index));
    if (!frame || server.send(*frame).failed())
      return false;
  }
  if (!send_control(server, gneiss::host::ipc_control_operation::stop, 100U)) {
    return false;
  }
  std::this_thread::sleep_for(50ms);
  gneiss::host::runtime_ipc_actions actions;
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (std::chrono::steady_clock::now() < deadline && !actions.request_exit) {
    if (session.pump(std::chrono::steady_clock::now(), actions) != gneiss::error::success) {
      return false;
    }
    std::this_thread::sleep_for(1ms);
  }
  return actions.request_exit && actions.property_writes.size() <= 32U &&
         session.state() == gneiss::host::runtime_ipc_state::stopping &&
         session.stop() == gneiss::error::success && server.stop() == gneiss::error::success;
}

bool test_control_lifecycle() {
  gneiss::ipc::transport server;
  if (server.start_server() != gneiss::error::success) {
    return false;
  }
  gneiss::host::runtime_ipc_session session(
      gneiss::test_support::make_protocol_registry(),
      {{"127.0.0.1", server.endpoint().port}, "secret", 3s, 3s});
  const auto now = std::chrono::steady_clock::now();
  if (session.start(now) != gneiss::error::success ||
      session.notify_running() != gneiss::error::success || !complete_handshake(server, session) ||
      session.state() != gneiss::host::runtime_ipc_state::running) {
    return false;
  }

  constexpr std::string_view source = "test";
  constexpr std::string_view category = "ipc";
  constexpr std::string_view text = "结构化日志";
  const gneiss::logging::record_view log_event{
      .message = {.severity = gneiss::logging::level::info,
                  .source = source,
                  .category = category,
                  .message = text,
                  .result = gneiss::error::success},
      .sequence = 1U,
      .timestamp_ns = 2U,
      .thread_id = 3U,
  };
  if (session.notify_log_event(log_event) != gneiss::error::success) {
    return false;
  }

  gneiss::host::runtime_ipc_actions actions;
  gneiss::ipc::envelope resync;
  if (gneiss::host::encode_ipc_inspection_resync(10U, resync) != gneiss::error::success ||
      server.send(resync) != gneiss::error::success ||
      !wait_for_action(session, actions,
                       &gneiss::host::runtime_ipc_actions::request_inspection_resync)) {
    return false;
  }

  if (!send_control(server, gneiss::host::ipc_control_operation::pause, 11U) ||
      !wait_for_action(session, actions, &gneiss::host::runtime_ipc_actions::pause_game) ||
      session.state() != gneiss::host::runtime_ipc_state::paused) {
    return false;
  }

  auto heartbeat = gneiss::protocol::encode(protocol_registry(), gneiss::host::session_ping,
                                            gneiss::host::ipc_session_heartbeat{42U}, 12U);
  if (!heartbeat || server.send(*heartbeat).failed())
    return false;
  const auto pong_deadline = std::chrono::steady_clock::now() + 3s;
  bool received_pong = false;
  bool received_log = false;
  while (std::chrono::steady_clock::now() < pong_deadline && (!received_pong || !received_log)) {
    if (session.pump(std::chrono::steady_clock::now(), actions) != gneiss::error::success) {
      return false;
    }
    std::vector<gneiss::ipc::transport_event> events;
    (void)server.drain_events(events);
    for (const auto& event : events) {
      if (event.type == gneiss::ipc::transport_event_type::envelope_received) {
        auto decoded_heartbeat = gneiss::protocol::decode(
            protocol_registry(), gneiss::host::session_pong, event.envelope);
        if (decoded_heartbeat && decoded_heartbeat->nonce == 42U) {
          received_pong = true;
        }
        auto decoded_log =
            gneiss::protocol::decode(protocol_registry(), gneiss::host::log_record, event.envelope);
        if (decoded_log && decoded_log->message.find("结构化日志") != std::string::npos) {
          received_log = true;
        }
      }
    }
  }
  if (!received_pong || !received_log) {
    return false;
  }

  if (!send_control(server, gneiss::host::ipc_control_operation::resume, 13U) ||
      !wait_for_action(session, actions, &gneiss::host::runtime_ipc_actions::resume_game) ||
      session.state() != gneiss::host::runtime_ipc_state::running) {
    return false;
  }
  if (!send_control(server, gneiss::host::ipc_control_operation::stop, 14U) ||
      !wait_for_action(session, actions, &gneiss::host::runtime_ipc_actions::request_exit) ||
      session.state() != gneiss::host::runtime_ipc_state::stopping) {
    return false;
  }
  return session.stop() == gneiss::error::success && server.stop() == gneiss::error::success;
}

bool test_handshake_timeout() {
  gneiss::ipc::transport server;
  if (server.start_server() != gneiss::error::success) {
    return false;
  }
  gneiss::host::runtime_ipc_session session(
      gneiss::test_support::make_protocol_registry(),
      {{"127.0.0.1", server.endpoint().port}, "secret", 10ms, 1s});
  const auto start = std::chrono::steady_clock::now();
  gneiss::host::runtime_ipc_actions actions;
  if (session.start(start) != gneiss::error::success ||
      session.pump(start + 10ms, actions) != gneiss::error::not_ready || !actions.request_exit ||
      actions.failure != gneiss::error::not_ready ||
      session.state() != gneiss::host::runtime_ipc_state::failed) {
    return false;
  }
  return session.stop() == gneiss::error::success && server.stop() == gneiss::error::success;
}

bool test_heartbeat_timeout() {
  gneiss::ipc::transport server;
  if (server.start_server() != gneiss::error::success) {
    return false;
  }
  gneiss::host::runtime_ipc_session session(
      gneiss::test_support::make_protocol_registry(),
      {{"127.0.0.1", server.endpoint().port}, "secret", 3s, 20ms});
  const auto start = std::chrono::steady_clock::now();
  gneiss::host::runtime_ipc_actions actions;
  if (session.start(start) != gneiss::error::success ||
      session.notify_running() != gneiss::error::success || !complete_handshake(server, session)) {
    return false;
  }
  const auto timeout_now = std::chrono::steady_clock::now() + 20ms;
  return session.pump(timeout_now, actions) == gneiss::error::not_ready && actions.request_exit &&
         session.state() == gneiss::host::runtime_ipc_state::failed &&
         session.stop() == gneiss::error::success && server.stop() == gneiss::error::success;
}

bool test_disconnect() {
  gneiss::ipc::transport server;
  if (server.start_server() != gneiss::error::success) {
    return false;
  }
  gneiss::host::runtime_ipc_session disconnected(
      gneiss::test_support::make_protocol_registry(),
      {{"127.0.0.1", server.endpoint().port}, "secret", 3s, 3s});
  if (disconnected.start(std::chrono::steady_clock::now()) != gneiss::error::success ||
      disconnected.notify_running() != gneiss::error::success ||
      !complete_handshake(server, disconnected) || server.stop() != gneiss::error::success) {
    return false;
  }
  gneiss::host::runtime_ipc_actions actions;
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (std::chrono::steady_clock::now() < deadline) {
    const auto operation = disconnected.pump(std::chrono::steady_clock::now(), actions);
    if (actions.request_exit) {
      return operation != gneiss::error::success &&
             disconnected.state() == gneiss::host::runtime_ipc_state::failed &&
             disconnected.stop() == gneiss::error::success;
    }
    std::this_thread::sleep_for(1ms);
  }
  return false;
}

} // namespace

int main() {
  if (!test_property_write_round_trip()) {
    std::fputs("IPC 测试失败：属性写入往返\n", stderr);
    return 1;
  }
  if (!test_control_lifecycle()) {
    std::fputs("IPC 测试失败：控制生命周期\n", stderr);
    return 2;
  }
  if (!test_property_flood_does_not_block_stop()) {
    std::fputs("IPC 测试失败：属性洪泛下停止\n", stderr);
    return 3;
  }
  if (!test_handshake_timeout()) {
    std::fputs("IPC 测试失败：握手超时\n", stderr);
    return 4;
  }
  if (!test_heartbeat_timeout()) {
    std::fputs("IPC 测试失败：心跳超时\n", stderr);
    return 5;
  }
  if (!test_disconnect()) {
    std::fputs("IPC 测试失败：连接断开\n", stderr);
    return 6;
  }
  return 0;
}
