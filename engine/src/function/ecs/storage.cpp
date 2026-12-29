// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <gneiss/function/ecs/detail/storage.h>
namespace gneiss::ecs {
namespace {
std::atomic_uint64_t domains{1};
using traits = entt::entt_traits<entt::entity>;
static_assert(traits::entity_mask == 0xfffffu && traits::version_mask == 0xfffu);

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
entity_id storage::create(caors::guid group) {
  auto id = allocate(group);
  if (id)
    notify({id, change_record::kind::create});
  return id;
}
entity_id storage::allocate(caors::guid group) {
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
  n.group = group;
  return wrap(e);
}
void storage::erase(entity_id id, bool publish) {
  if (publish)
    notify({id, change_record::kind::destroy});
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
// 分组内父子不能跨归属。先完整收集，再按子先父后一次移除，已迁出的子树不参与。
bool storage::destroy_group(caors::guid group) {
  if (!idle() || !group)
    return false;
  guard lock(editing_);
  auto nodes = members(group);
  for (auto i = nodes.rbegin(); i != nodes.rend(); ++i)
    erase(*i);
  return !nodes.empty();
}
std::vector<entity_id> storage::members(caors::guid group) {
  std::vector<entity_id> nodes;
  for (auto e : registry_.view<node>()) {
    auto& n = registry_.get<node>(e);
    if (n.group == group && !n.parent)
      nodes.push_back(wrap(e));
  }
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& children = info(nodes[i]).children;
    nodes.insert(nodes.end(), children.begin(), children.end());
  }
  return nodes;
}
}
