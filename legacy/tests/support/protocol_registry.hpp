// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/protocol/registration.hpp>
#include <stdexcept>

namespace gneiss::test_support {
/** 测试对端独立发布协议类型，登记失败直接终止用例。 */
inline meta::registry_ref make_protocol_registry() {
  auto result = create_engine_registry(protocol::register_types);
  if (!result)
    throw std::runtime_error("测试协议表发布失败");
  return std::move(*result);
}
inline const meta::registry_ref& protocol_registry() {
  static const auto registry = make_protocol_registry();
  return registry;
}
}
