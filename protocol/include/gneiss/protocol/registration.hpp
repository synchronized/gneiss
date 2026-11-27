// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

#include <gneiss/engine/core/base/error.hpp>

namespace gneiss::meta {
class registry_builder;
}
namespace gneiss::protocol {
/** 发布前向宿主表登记协议消息、枚举及字段规则。 */
[[nodiscard]] error register_types(meta::registry_builder& builder);
}
