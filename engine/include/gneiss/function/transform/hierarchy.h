// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/transform.h>
#include <gneiss/function/ecs/entity.h>
#include <optional>
#include <span>
#include <vector>

namespace gneiss {
namespace ecs {
class entity_store;
}
/// 局部姿态沿用 Caors TRS 的组件和反射身份。
using local_transform = caors::transform;
/// 传播得到的完整仿射矩阵，保留非均匀缩放与剪切。
using world_transform = caors::mat4;

/// 单个实体在同一次已提交姿态下的层级快照。子列表独立持有，实体身份仍须由原世界复核。
class hierarchy {
  ecs::entity_id parent_;
  std::vector<ecs::entity_id> children_;
  world_transform matrix_;
  std::uint64_t revision_;
  hierarchy(const ecs::entity_store&, ecs::entity_id, const world_transform&);

public:
  /// 在 Game 线程结构边界读取。实体无效、正在借用或姿态未传播时返回空，不隐式更新。
  [[nodiscard]] static std::optional<hierarchy> read(const ecs::entity_store&, ecs::entity_id);
  [[nodiscard]] ecs::entity_id parent() const noexcept { return parent_; }
  /// 按兄弟顺序借用，至本快照移动、赋值或销毁时失效。
  [[nodiscard]] std::span<const ecs::entity_id> children() const& noexcept { return children_; }
  std::span<const ecs::entity_id> children() const&& = delete;
  [[nodiscard]] world_transform matrix() const noexcept { return matrix_; }
  [[nodiscard]] std::uint64_t pose_revision() const noexcept { return revision_; }
};
}
