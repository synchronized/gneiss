// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "function/world/storage.hpp"
#include <caors/core/unique_function.h>
#include <memory>

namespace gneiss::ecs {
enum class outcome { pending, applying, committed, rejected, cancelled };
class transaction;
class ticket {
  friend class command_buffer;
  friend class transaction;
  struct state {
    std::atomic<outcome> status{outcome::pending};
    std::vector<entity_id> created;
  };
  std::shared_ptr<state> result_;
  explicit ticket(std::shared_ptr<state> value) : result_(std::move(value)) {}

public:
  ticket() = default;
  [[nodiscard]] outcome status() const {
    return result_ ? result_->status.load() : outcome::cancelled;
  }
  // 只有在独占窗口领取命令前才能取消。
  bool cancel() const noexcept {
    auto expected = outcome::pending;
    return result_ && result_->status.compare_exchange_strong(expected, outcome::cancelled);
  }
  [[nodiscard]] entity_id created(std::size_t index = 0) const {
    return status() == outcome::committed && index < result_->created.size()
               ? result_->created[index]
               : entity_id{};
  }
};
// 原子批次只允许建立新实体、安装组件和连接批内父子关系。已有实体单项修改走普通命令。
class transaction {
  friend class command_buffer;
  struct step {
    std::size_t target;
    caors::unique_function<bool(storage&, entity_id)> apply;
  };
  std::shared_ptr<ticket::state> state_ = std::make_shared<ticket::state>();
  std::vector<caors::guid> scenes_;
  std::vector<step> steps_;
  std::vector<std::pair<std::size_t, std::size_t>> links_;
  bool valid_{true};
  bool run(storage& data) {
    if (!valid_ || scenes_.empty())
      return false;
    auto& ids = state_->created;
    ids.reserve(scenes_.size());
    struct cleanup {
      storage& data;
      std::vector<entity_id>& ids;
      bool committed{};
      ~cleanup() {
        if (!committed)
          for (auto i = ids.rbegin(); i != ids.rend(); ++i)
            if (data.alive(*i))
              data.destroy(*i, true);
      }
    } rollback{data, ids};
    for (auto scene : scenes_) {
      auto id = data.create(scene);
      if (!id)
        return false;
      ids.push_back(id);
    }
    for (auto& op : steps_)
      if (!op.apply(data, ids[op.target]))
        return false;
    for (auto [child, parent] : links_)
      if (!data.reparent(ids[child], ids[parent]))
        return false;
    rollback.committed = true;
    return true;
  }

public:
  class pending {
    friend class transaction;
    std::weak_ptr<ticket::state> owner_;
    std::size_t index_;
    pending(const std::shared_ptr<ticket::state>& owner, std::size_t index)
        : owner_(owner), index_(index) {}
  };
  [[nodiscard]] pending create(caors::guid scene = {}) {
    scenes_.push_back(scene);
    return {state_, scenes_.size() - 1};
  }
  template <class T> bool install(pending id, T value) {
    if (id.owner_.lock() != state_ || !state_)
      return valid_ = false;
    steps_.push_back(
        {id.index_, caors::unique_function<bool(storage&, entity_id)>{
                        [v = std::move(value)](storage& data, entity_id target) mutable {
                          return data.install(target, std::move(v));
                        }}});
    return true;
  }
  bool parent(pending child, pending parent) {
    if (!state_ || child.owner_.lock() != state_ || parent.owner_.lock() != state_)
      return valid_ = false;
    links_.emplace_back(child.index_, parent.index_);
    return true;
  }
};
class command_buffer {
  friend class scheduler;
  struct command {
    std::shared_ptr<ticket::state> result;
    caors::unique_function<bool(storage&)> apply;
  };
  std::vector<command> queue_;
  template <class F> ticket add(F&& fn) {
    auto result = std::make_shared<ticket::state>();
    queue_.push_back({result, caors::unique_function<bool(storage&)>{std::forward<F>(fn)}});
    return ticket{result};
  }
  void flush(storage& data) {
    command_buffer batch;
    batch.queue_.swap(queue_);
    for (auto& op : batch.queue_) {
      auto expected = outcome::pending;
      if (!op.result->status.compare_exchange_strong(expected, outcome::applying))
        continue;
      struct finish {
        ticket::state& result;
        outcome final_status = outcome::rejected;
        ~finish() { result.status.store(final_status); }
      } completion{*op.result};
      if (op.apply(data))
        completion.final_status = outcome::committed;
    }
  }

public:
  command_buffer() = default;
  command_buffer(const command_buffer&) = delete;
  ~command_buffer() {
    for (auto& op : queue_)
      if (op.result->status.load() == outcome::pending)
        op.result->status.store(outcome::cancelled);
  }
  [[nodiscard]] ticket submit(transaction&& tx) {
    if (!tx.state_)
      return {};
    auto result = tx.state_;
    queue_.push_back(
        {result, caors::unique_function<bool(storage&)>{
                     [batch = std::move(tx)](storage& data) mutable { return batch.run(data); }}});
    return ticket{result};
  }
  template <class T> ticket install(entity_id id, T value) {
    return add(
        [id, v = std::move(value)](storage& d) mutable { return d.install(id, std::move(v)); });
  }
  template <class T> ticket replace(stamp expected, T value) {
    return add([expected, v = std::move(value)](storage& d) mutable {
      return d.replace(expected, std::move(v));
    });
  }
  template <class T> ticket remove(entity_id id) {
    return add([id](storage& d) { return d.remove<T>(id); });
  }
  ticket destroy(entity_id id, bool recursive = false) {
    return add([=](storage& d) { return d.destroy(id, recursive); });
  }
  ticket transfer(entity_id id, caors::guid scene, entity_id parent = {},
                  preservation mode = preservation::local) {
    return add([=](storage& d) { return d.transfer(id, scene, parent, mode); });
  }
  ticket reparent(entity_id id, entity_id parent, preservation mode = preservation::local) {
    return add([=](storage& d) { return d.reparent(id, parent, mode); });
  }
};
}
