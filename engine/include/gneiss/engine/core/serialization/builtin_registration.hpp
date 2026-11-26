// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/serialization/export.hpp>

#include <gneiss/engine/core/meta/registry.hpp>

namespace gneiss::serialization {
/** 注册基础值、数学类型及其持久化策略；不冻结，重复注册按普通注册规则失败。 */
GNEISS_SERIALIZATION_API error register_builtin_types(meta::registry_builder&);
GNEISS_SERIALIZATION_API error register_builtin_types(const meta::registry_ref&);
inline error register_builtin_types() { return register_builtin_types(meta::default_registry()); }
}
