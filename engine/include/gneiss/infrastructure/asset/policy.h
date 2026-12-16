// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <cstdint>

namespace gneiss::asset {
/// 资产操作失败原因。
enum class error {
  invalid,
  missing,
  removed,
  closed,
  type_mismatch,
  unsupported,
  stale,
  busy,
  read,
  decode,
  budget,
  cancelled,
  corrupt,
  wrong_target,
  bounds,
  wait_cycle,
  retention_cycle
};
using variant = std::uint32_t;
enum class requirement : std::uint32_t { reference, required, optional_skip };
enum class binding : std::uint32_t { identity, live, pinned };
enum class stage : std::uint32_t { deferred, before_decode, before_publish };
}
