// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <compare>
#include <cstdint>

namespace gneiss::ecs {
/// 非拥有实体身份。空值无效，非空值仍须交给所属 World 验证。
class entity_id {
  friend class storage;
  std::uint64_t value_{};
  explicit entity_id(std::uint64_t value) : value_(value) {}

public:
  entity_id() = default;
  explicit operator bool() const noexcept { return value_ != 0; }
  auto operator<=>(const entity_id&) const = default;
};
static_assert(sizeof(entity_id) == 8);
struct stamp {
  entity_id entity;
  std::uint64_t instance, revision;
  bool operator==(const stamp&) const = default;
};
}

namespace gneiss {
/// 调整父子关系或迁移子树时保留局部或世界姿态。无法表达的世界姿态会使操作失败。
enum class reparent_mode { local, world };
}
