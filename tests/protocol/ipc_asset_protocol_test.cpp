// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "../support/protocol_registry.hpp"
#include <cstdio>
#include <gneiss/protocol/ipc_asset_protocol.hpp>
#include <source_location>
#include <stdexcept>
using namespace gneiss;
using namespace gneiss::host;
void check(bool v, std::source_location loc = std::source_location::current()) {
  if (!v)
    throw std::runtime_error("资产协议验证失败，行=" + std::to_string(loc.line()));
}
using gneiss::test_support::protocol_registry;

int main() try {
  const ipc_asset_reload_request request{7,
                                         11,
                                         {{"asset://a.texture", ipc_asset_type::texture},
                                          {"asset://b.mesh", ipc_asset_type::static_mesh}}};
  for (const auto* message : {&asset_reload, &asset_resync}) {
    auto encoded = protocol::encode(protocol_registry(), *message, request, 19);
    check(bool(encoded));
    auto value = protocol::decode(protocol_registry(), *message, *encoded);
    check(value && value->session_id == 7 && value->revision == 11 && value->assets.size() == 2 &&
          value->assets[1].type == ipc_asset_type::static_mesh);
    check(!protocol::encode(protocol_registry(), *message, request));
    for (const std::string_view text :
         {"{}", R"({"session_id":7,"revision":11,"assets":[]})",
          R"({"session_id":7,"revision":11,"assets":[{"uri":"asset://a","type":"unknown"}]})"}) {
      encoded->payload.assign(text.begin(), text.end());
      check(!protocol::decode(protocol_registry(), *message, *encoded));
    }
  }
  auto invalid = request;
  auto authored = request;
  const auto material_id = guid::literal("60734e2b-3ebd-4f32-baff-f25f1dd0803e");
  authored.assets = {{.uri = {}, .type = ipc_asset_type::material, .asset_id = material_id}};
  for (auto* descriptor : {&asset_reload, &asset_resync}) {
    auto wire = protocol::encode(protocol_registry(), *descriptor, authored, 21);
    check(wire.ok());
    auto decoded = protocol::decode(protocol_registry(), *descriptor, *wire);
    check(decoded && decoded->assets.front().asset_id == material_id &&
          decoded->assets.front().uri.empty());
  }
  authored.assets.front().uri = "asset://old.material.json";
  check(!protocol::encode(protocol_registry(), asset_reload, authored, 21));
  authored.assets.front().asset_id = {};
  check(!protocol::encode(protocol_registry(), asset_reload, authored, 21));
  invalid.assets.push_back(invalid.assets.front());
  check(!protocol::encode(protocol_registry(), asset_reload, invalid, 19));
  invalid = request;
  invalid.assets.front().uri = "asset://../escape";
  check(!protocol::encode(protocol_registry(), asset_reload, invalid, 19));
  invalid = request;
  invalid.assets.front().type = ipc_asset_type::prefab;
  check(!protocol::encode(protocol_registry(), asset_reload, invalid, 19));
  invalid.assets.resize(1);
  check(bool(protocol::encode(protocol_registry(), asset_reload, invalid, 19)));
  invalid = request;
  invalid.assets.clear();
  for (unsigned i = 0; i < 1025; ++i)
    invalid.assets.push_back({"asset://" + std::to_string(i), ipc_asset_type::texture});
  check(!protocol::encode(protocol_registry(), asset_reload, invalid, 19));
  auto cancel =
      protocol::encode(protocol_registry(), asset_cancel, ipc_asset_cancel_request{7, 11});
  check(cancel && protocol::decode(protocol_registry(), asset_cancel, *cancel));
  cancel->request_id = 1;
  check(!protocol::decode(protocol_registry(), asset_cancel, *cancel));
  cancel->request_id = 0;
  cancel->payload.resize(257);
  check(!protocol::decode(protocol_registry(), asset_cancel, *cancel));
  ipc_asset_reload_result response{
      .session_id = 7,
      .revision = 11,
      .status = ipc_asset_apply_status::failed,
      .message = "部分失败",
      .completed_assets = 1,
      .total_assets = 2,
      .items = {{request.assets[0], error::success, true}, {request.assets[1], error::io, false}}};
  for (const auto* message : {&asset_reload_result, &asset_resync_result}) {
    auto encoded = protocol::encode(protocol_registry(), *message, response, 19);
    check(bool(encoded));
    auto value = protocol::decode(protocol_registry(), *message, *encoded);
    check(value && value->items.size() == 2 && value->items[0].applied &&
          !value->items[1].applied && value->items[1].operation == error::io &&
          value->message == response.message);
    const std::string original(encoded->payload.begin(), encoded->payload.end());
    for (const auto replacement : {"1", "-999", "null", "1.5"}) {
      auto text = original;
      const auto marker = text.find("\"operation\":0");
      check(marker != std::string::npos);
      text.replace(marker + 12, 1, replacement);
      encoded->payload.assign(text.begin(), text.end());
      check(!protocol::decode(protocol_registry(), *message, *encoded));
    }
    encoded->kind = ipc::message_kind::event;
    check(!protocol::decode(protocol_registry(), *message, *encoded));
  }
  response.items[1].applied = true;
  check(!protocol::encode(protocol_registry(), asset_reload_result, response, 19));
  response.items.clear();
  response.status = ipc_asset_apply_status::preparing;
  response.can_cancel = true;
  auto progress = protocol::encode(protocol_registry(), asset_progress, response);
  check(progress && protocol::decode(protocol_registry(), asset_progress, *progress));
  check(!protocol::encode(protocol_registry(), asset_reload_result, response, 19));
  response.status = ipc_asset_apply_status::uploading;
  check(!protocol::encode(protocol_registry(), asset_progress, response));
  response.can_cancel = false;
  check(bool(protocol::encode(protocol_registry(), asset_progress, response)));
  response.status = ipc_asset_apply_status::cancelled;
  check(!protocol::encode(protocol_registry(), asset_progress, response));
  check(bool(protocol::encode(protocol_registry(), asset_reload_result, response, 19)));
  response.total_assets = 257;
  check(!protocol::encode(protocol_registry(), asset_reload_result, response, 19));
  check(ipc_asset_operations().size() == 4);
  return 0;
} catch (const std::exception& e) {
  std::fprintf(stderr, "%s\n", e.what());
  return 1;
}
