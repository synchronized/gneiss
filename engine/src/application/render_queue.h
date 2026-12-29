// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_binding.h"
#include "render_extract.h"
#include <deque>
#include <gneiss/function/scene/mesh_renderer.h>
#include <set>

namespace gneiss::extract {
// Game 域按绑定独占。队列只保留值和身份，关闭后由绑定表卸下代理。
class mesh_queue {
  using service = rendering::service;
  using id = ecs::entity_id;
  using point = granit::rendering::sync_point;
  using record = ecs::change_record;

public:
  struct packet {
    service::binding target;
    point base;
    std::uint64_t frame;
    scene values;
    std::vector<id> removed;
    std::vector<record> structure;
    bool restore{}, reconcile{};
    std::size_t scanned{};
    // 包拥有的连续存储。共享的不可变覆盖和纹理驻留由原资源所有者计费。
    std::size_t bytes() const {
      auto total = sizeof(packet) + values.meshes.capacity() * sizeof(mesh_pose) +
                   removed.capacity() * sizeof(id) + structure.capacity() * sizeof(record);
      for (const auto& pose : values.meshes) {
        const auto& slots = pose.resources.additional_surfaces;
        total += slots.capacity() * sizeof(slots.front());
      }
      return total;
    }
  };

private:
  service::binding channel_;
  std::shared_ptr<ecs::change_batch> inbox_;
  std::set<id> selected_, active_, pending_;
  std::deque<packet> packets_;
  point tail_;
  const std::size_t budget_;
  std::uint64_t frame_{};
  bool reset_{}, full_{};

public:
  mesh_queue(world& owner, service::binding channel, point initial, std::span<const id> selection,
             std::size_t limit = 16384, std::size_t budget = 16u << 20)
      : channel_(std::move(channel)), tail_(initial), budget_(budget) {
    if (channel_ && channel_->stop == owner.get_stop_token() && budget) {
      full_ = initial.sequence != 0;
      inbox_ = owner.entities().observe_changes(limit);
      for (auto entity : selection)
        select(entity, true);
    }
  }
  mesh_queue(const mesh_queue&) = delete;
  void select(id entity, bool include) {
    pending_.insert(entity);
    if (include)
      selected_.insert(entity);
    else
      selected_.erase(entity);
  }
  // 资源换版和驻留变化没有逐实体日志，保留全量比较。
  void invalidate_resources() { full_ = true; }
  void close() {
    inbox_.reset();
    packets_.clear();
    pending_.clear();
    active_.clear();
    selected_.clear();
  }
  const packet* front() const { return packets_.empty() ? nullptr : &packets_.front(); }

  bool capture(world& owner, id camera_id, id sun_id) {
    auto& data = owner.entities();
    if (!inbox_ || channel_->stop != owner.get_stop_token() || channel_->stop.stop_requested() ||
        !data.at_structural_boundary() || !data.poses_ready() || frame_ == UINT64_MAX ||
        packets_.size() == 2 ||
        (!packets_.empty() && (packets_.back().restore || packets_.back().reconcile)))
      return false;
    packet next{channel_, tail_, frame_ + 1, {}, {}, {}};
    next.restore = reset_ || inbox_->overflowed() || tail_.sequence == UINT64_MAX;
    next.reconcile = full_ && !next.restore;
    auto dirty = pending_;
    for (auto item : inbox_->records()) {
      if (!selected_.contains(item.entity))
        continue;
      using kind = record::kind;
      if (item.action != kind::pose && item.action != kind::destroy &&
          item.action != kind::create && item.component != typeid(mesh_renderer) &&
          item.component != typeid(mesh_renderer_description))
        continue;
      dirty.insert(item.entity);
      if (item.action != kind::write && item.action != kind::pose)
        next.structure.push_back(item);
    }
    if (next.restore || next.reconcile)
      dirty.insert(selected_.begin(), selected_.end());
    next.scanned = dirty.size();
    std::vector<id> changed;
    for (auto entity : dirty) {
      if (selected_.contains(entity) &&
          (data.version<mesh_renderer>(entity) || data.version<mesh_renderer_description>(entity)))
        changed.push_back(entity);
      else if (active_.contains(entity))
        next.removed.push_back(entity);
    }
    auto values = read(owner, camera_id, sun_id, changed);
    if (!values)
      return false;
    next.values = std::move(*values);
    // 超过软预算的大包独占队列，避免完整恢复永久饥饿。被拒绝时保留收件箱。
    if (front()) {
      const auto occupied = front()->bytes();
      if (occupied >= budget_ || next.bytes() > budget_ - occupied)
        return false;
    }
    packets_.push_back(std::move(next));
    auto& stored = packets_.back();
    for (auto entity : stored.removed)
      active_.erase(entity);
    active_.insert(changed.begin(), changed.end());
    if (!stored.restore && !stored.reconcile && (!changed.empty() || !stored.removed.empty()))
      ++tail_.sequence;
    ++frame_;
    pending_.clear();
    inbox_->clear();
    reset_ = full_ = false;
    return true;
  }

  // 仅应用成功才出队。快照发布独立推进，不得倒退这里的确认位置。
  bool apply(service& host, const service::mesh_resources& resources,
             std::span<const service::slot_binding> slots = {}) {
    auto current = host.applied(channel_);
    if (!front() || !current || channel_->stop.stop_requested())
      return false;
    const auto& p = *front();
    if (*current != p.base) {
      // 服务已切换基线，旧队列整体失效。下一次从当前选择重建。
      packets_.clear();
      tail_ = *current;
      active_.clear();
      reset_ = true;
      return false;
    }
    auto next = p.base;
    if (p.restore) {
      if (!host.restore_meshes(channel_, p.values.meshes, resources, slots))
        return false;
    } else if (p.reconcile) {
      if (!host.sync_meshes(channel_, p.values.meshes, resources, slots))
        return false;
    } else if (!p.values.meshes.empty() || !p.removed.empty()) {
      ++next.sequence;
      if (!host.apply_meshes(channel_, next, p.values.meshes, p.removed, resources, slots))
        return false;
    }
    packets_.pop_front();
    if (packets_.empty())
      tail_ = *host.applied(channel_);
    return true;
  }
};
}
