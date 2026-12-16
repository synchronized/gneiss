// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <cstdint>

namespace gneiss::vfs {
/// 非拥有挂载身份，卸载后失效。
struct mount_id {
  std::uint64_t value{};
  bool operator==(const mount_id&) const = default;
};
}
