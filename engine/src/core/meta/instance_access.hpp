// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta::detail {
/** Meta 与序列化的私有协作协议；管理临时存储与候选提交，业务层仅表达读写意图。 */
struct instance_access {
  static GNEISS_META_API error read(const const_value_ref&,
                                    const std::function<error(const const_instance&)>&);
  static GNEISS_META_API error replace(const value_ref&,
                                       const std::function<error(const instance&)>&);
  static error edit(const value_ref&, const std::function<error(const instance&)>&);
};
}
