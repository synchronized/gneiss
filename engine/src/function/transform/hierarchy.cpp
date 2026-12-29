// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <gneiss/function/ecs/entity_store.h>
#include <gneiss/function/transform/hierarchy.h>

namespace gneiss {
hierarchy::hierarchy(const ecs::entity_store& data, ecs::entity_id id, const world_transform& pose)
    : parent_(data.parent(id)), children_(data.children(id)), matrix_(pose),
      revision_(data.pose_revision(id)) {}
std::optional<hierarchy> hierarchy::read(const ecs::entity_store& data, ecs::entity_id id) {
  if (!data.at_structural_boundary())
    return {};
  auto pose = data.matrix(id);
  if (!pose)
    return {};
  return hierarchy(data, id, *pose);
}
}

namespace gneiss::ecs {
namespace {
bool finite(const caors::mat4& m) {
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      if (!std::isfinite(m[i][j]))
        return false;
  return true;
}
}
std::optional<caors::mat4> storage::compute(entity_id id) const {
  caors::mat4 result{1};
  for (auto e = id; e; e = info(e).parent) {
    if (auto* t = registry_.try_get<cell<caors::transform>>(raw(e))) {
      if (!acceptable(t->value))
        return {};
      result = caors::math::to_matrix(t->value) * result;
    }
  }
  if (!finite(result))
    return {};
  return result;
}
bool storage::move(entity_id id, entity_id parent, caors::guid group, reparent_mode mode,
                   bool transfer) {
  if (!alive(id) || (parent && (!valid(parent) || info(parent).group != group)))
    return false;
  guard lock(editing_);
  for (auto p = parent; p; p = info(p).parent)
    if (p == id)
      return false;
  auto& n = info(id);
  if (n.parent == parent && n.group == group)
    return true;
  auto list = transfer ? subtree(id) : std::vector<entity_id>{};
  std::optional<caors::transform> next;
  if (mode == reparent_mode::world) {
    auto old = compute(id), base = compute(parent);
    if (!old || !base)
      return false;
    auto inv = caors::math::try_inverse_affine(*base);
    if (!inv)
      return false;
    next = caors::math::try_decompose_trs(*inv * *old);
    if (!next || !acceptable(*next))
      return false;
  }
  if (parent) {
    auto& children = info(parent).children;
    if (children.size() == children.capacity())
      children.reserve(children.size() * 2 + 1);
  }
  if (next) {
    auto* t = registry_.try_get<cell<caors::transform>>(raw(id));
    if (t) {
      t->value = *next;
      touch(id, *t);
    } else {
      if (serial_ == UINT64_MAX)
        return false;
      registry_.emplace<cell<caors::transform>>(raw(id),
                                                cell<caors::transform>{++serial_, 1, *next});
    }
  }
  if (n.parent)
    std::erase(info(n.parent).children, id);
  if (parent)
    info(parent).children.push_back(id);
  n.parent = parent;
  poses_ready_ = false;
  n.dirty = true;
  for (auto e : list)
    info(e).group = group;
  return true;
}
bool storage::reparent(entity_id id, entity_id parent, reparent_mode mode) {
  return alive(id) && move(id, parent, info(id).group, mode, false);
}
bool storage::transfer(entity_id id, caors::guid group, entity_id parent, reparent_mode mode) {
  return move(id, parent, group, mode, true);
}
std::optional<caors::mat4> storage::matrix(entity_id id) const {
  if (!alive(id))
    return {};
  for (auto e = id; e; e = info(e).parent)
    if (info(e).dirty)
      return {};
  return info(id).matrix;
}
bool storage::propagate() { return propagate(true); }
bool storage::propagate(bool publish) {
  if (!idle())
    return false;
  guard lock(editing_);
  // 先计算所有受影响节点，再一次发布，避免非法输入导致半棵树更新。
  struct change {
    entity_id id;
    caors::mat4 matrix;
  };
  std::vector<change> pending;
  for (auto e : registry_.view<node>()) {
    auto& n = registry_.get<node>(e);
    if (!n.dirty)
      continue;
    auto p = n.parent;
    while (p && !info(p).dirty)
      p = info(p).parent;
    if (!p)
      pending.push_back({wrap(e), n.parent ? info(n.parent).matrix : caors::mat4{1}});
  }
  for (std::size_t i = 0; i < pending.size(); ++i) {
    auto id = pending[i].id;
    auto value = pending[i].matrix;
    if (auto* t = registry_.try_get<cell<caors::transform>>(raw(id))) {
      if (!acceptable(t->value))
        return false;
      value *= caors::math::to_matrix(t->value);
    }
    if (!finite(value))
      return false;
    pending[i].matrix = value;
    for (auto child : info(id).children)
      pending.push_back({child, value});
  }
  if (!publish)
    return true;
  poses_ready_ = true;
  for (auto& change : pending) {
    auto& n = info(change.id);
    n.matrix = change.matrix;
    n.dirty = false;
    ++n.revision;
    notify({change.id, change_record::kind::pose});
  }
  return true;
}
}
