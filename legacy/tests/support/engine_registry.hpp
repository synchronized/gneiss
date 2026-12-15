// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/function/meta_registration.hpp>
#include <stdexcept>
#include <utility>

namespace gneiss::test_support {
/** 为当前测试宿主发布独立的内置类型表，失败即中止用例。 */
inline meta::registry_ref make_engine_registry() {
  auto registry = create_engine_registry();
  if (!registry)
    throw std::runtime_error("测试宿主注册表发布失败");
  return std::move(*registry);
}
}
