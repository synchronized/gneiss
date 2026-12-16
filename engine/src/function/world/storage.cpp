// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/world/storage.hpp"
#include <algorithm>
namespace gneiss::ecs {
namespace {
std::atomic_uint64_t domains{1};
using traits = entt::entt_traits<entt::entity>;
static_assert(traits::entity_mask == 0xfffffu && traits::version_mask == 0xfffu);
bool finite(const caors::mat4& m) {
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      if (!std::isfinite(m[i][j]))
        return false;
  return true;
}
}
storage::storage()
    : domain_([] {
        auto n = domains.fetch_add(1);
        return n <= UINT32_MAX ? n << 32 : 0;
      }()) {
  registry_.storage<node>();
  registry_.storage<cell<caors::transform>>();
}
bool storage::valid(entity_id id) const {
  return id && (id.value_ >> 32) == (domain_ >> 32) && registry_.valid(raw(id)) &&
         registry_.all_of<node>(raw(id));
}
entity_id storage::create(caors::guid scene) {
  if (!idle() || !domain_)
    return {};
  guard lock(editing_);
  auto& entities = registry_.storage<entt::entity>();
  if (entities.free_list() >= traits::entity_mask)
    return {};
  auto e = registry_.create();
  struct rollback {
    entt::registry& data;
    entt::entity candidate;
    ~rollback() {
      if (candidate != entt::null)
        data.destroy(candidate);
    }
  } pending{registry_, e};
  auto& n = registry_.emplace<node>(e);
  pending.candidate = entt::null;
  n.scene = scene;
  return wrap(e);
}
void storage::erase(entity_id id) {
  auto e = raw(id);
  if (entt::to_version(e) + 1u == traits::version_mask) {
    // 保留占位实体，清除全部用户数据和存活标记，禁止有限代次回绕。
    for (auto&& [key, pool] : registry_.storage()) {
      (void)key;
      pool.remove(e);
    }
  } else
    registry_.destroy(e);
}
std::vector<entity_id> storage::subtree(entity_id root) const {
  std::vector<entity_id> result{root};
  for (std::size_t i = 0; i < result.size(); ++i) {
    auto& list = info(result[i]).children;
    result.insert(result.end(), list.begin(), list.end());
  }
  return result;
}
bool storage::destroy(entity_id id, bool recursive) {
  if (!alive(id) || (!recursive && !info(id).children.empty()))
    return false;
  guard lock(editing_);
  auto list = subtree(id);
  if (auto p = info(id).parent)
    std::erase(info(p).children, id);
  for (auto it = list.rbegin(); it != list.rend(); ++it)
    erase(*it);
  return true;
}
// 场景内父子不能跨归属。先完整收集，再按子先父后一次移除，已迁出的子树不参与。
bool storage::destroy_members(caors::guid scene) {
  if (!idle() || !scene)
    return false;
  guard lock(editing_);
  auto nodes = members(scene);
  for (auto i = nodes.rbegin(); i != nodes.rend(); ++i)
    erase(*i);
  return !nodes.empty();
}
std::vector<entity_id> storage::members(caors::guid scene) {
  std::vector<entity_id> nodes;
  for (auto e : registry_.view<node>()) {
    auto& n = registry_.get<node>(e);
    if (n.scene == scene && !n.parent)
      nodes.push_back(wrap(e));
  }
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& children = info(nodes[i]).children;
    nodes.insert(nodes.end(), children.begin(), children.end());
  }
  return nodes;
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
bool storage::move(entity_id id, entity_id parent, caors::guid scene, preservation mode,
                   bool transfer) {
  if (!alive(id) || (parent && (!valid(parent) || info(parent).scene != scene)))
    return false;
  guard lock(editing_);
  for (auto p = parent; p; p = info(p).parent)
    if (p == id)
      return false;
  auto& n = info(id);
  if (n.parent == parent && n.scene == scene)
    return true;
  auto list = transfer ? subtree(id) : std::vector<entity_id>{};
  std::optional<caors::transform> next;
  if (mode == preservation::world) {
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
  n.dirty = true;
  for (auto e : list)
    info(e).scene = scene;
  return true;
}
bool storage::reparent(entity_id id, entity_id parent, preservation mode) {
  return alive(id) && move(id, parent, info(id).scene, mode, false);
}
bool storage::transfer(entity_id id, caors::guid scene, entity_id parent, preservation mode) {
  return move(id, parent, scene, mode, true);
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
  for (auto& change : pending) {
    auto& n = info(change.id);
    n.matrix = change.matrix;
    n.dirty = false;
    ++n.revision;
  }
  return true;
}
}
