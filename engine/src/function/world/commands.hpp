// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "function/world/storage.hpp"
#include <caors/core/unique_function.h>
#include <memory>
#include <stop_token>
#include <tuple>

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
  // 普通命令在领取前可取消，事务在候选最终校验完成前仍可取消。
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
// 拟建实体与已有组件共用最终校验。已有实例每批只允许一次无失败修改。
class transaction {
  friend class component_adapter;
  friend class command_buffer;
  struct step {
    std::size_t target;
    caors::unique_function<bool(storage&, entity_id)> apply;
  };
  std::shared_ptr<ticket::state> state_ = std::make_shared<ticket::state>();
  std::vector<caors::guid> scenes_;
  std::vector<step> steps_;
  std::vector<std::pair<std::size_t, std::size_t>> links_;
  struct change {
    stamp expected;
    bool (*valid)(const storage&, stamp);
    caors::unique_function<void(storage&) noexcept> commit;
  };
  std::vector<change> changes_;
  template <class T, class F> bool stage(stamp expected, F&& fn) {
    static_assert(std::is_same_v<T, std::remove_cvref_t<T>>);
    if (!state_ || !expected.entity || !expected.instance)
      return valid_ = false;
    for (auto& item : changes_)
      if (item.expected.entity == expected.entity && item.expected.instance == expected.instance)
        return valid_ = false;
    changes_.push_back({expected,
                        [](const storage& data, stamp s) { return data.version<T>(s.entity) == s; },
                        caors::unique_function<void(storage&) noexcept>{std::forward<F>(fn)}});
    return true;
  }
  bool valid_{true};
  bool run(storage& data) {
    if (!valid_ || (scenes_.empty() && changes_.empty()))
      return false;
    auto& ids = state_->created;
    ids.reserve(scenes_.size());
    struct cleanup {
      storage& data;
      std::vector<entity_id>& ids;
      bool committed{};
      ~cleanup() {
        if (committed)
          return;
        // 所有边均在候选集合内部，逐一回收无需再分配遍历队列。
        storage::guard lock(data.editing_);
        for (auto it = ids.rbegin(); it != ids.rend(); ++it)
          data.erase(*it);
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
    for (auto& item : changes_)
      if (!item.valid(data, item.expected))
        return false;
    auto expected = outcome::pending;
    if (!state_->status.compare_exchange_strong(expected, outcome::applying))
      return false;
    storage::guard lock(data.editing_);
    for (auto& item : changes_)
      item.commit(data);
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
  template <class T, class... A> bool emplace(pending id, A... args) {
    if (id.owner_.lock() != state_ || !state_)
      return valid_ = false;
    steps_.push_back(
        {id.index_, caors::unique_function<bool(storage&, entity_id)>{
                        [values = std::make_tuple(std::move(args)...)](storage& data,
                                                                       entity_id target) mutable {
                          return std::apply(
                              [&](auto&&... v) { return data.emplace<T>(target, std::move(v)...); },
                              std::move(values));
                        }}});
    return true;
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
  template <class T> bool replace(stamp expected, T value) {
    static_assert(std::is_nothrow_move_assignable_v<T>);
    if (!storage::acceptable(value))
      return valid_ = false;
    return stage<T>(expected,
                    [id = expected.entity, v = std::move(value)](storage& data) mutable noexcept {
                      auto& c = data.registry_.get<storage::cell<T>>(storage::raw(id));
                      c.value = std::move(v);
                      data.touch(id, c);
                    });
  }
  template <class T> bool remove(stamp expected) {
    return stage<T>(expected, [id = expected.entity](storage& data) noexcept {
      data.registry_.remove<storage::cell<T>>(storage::raw(id));
      if constexpr (std::is_same_v<T, caors::transform>)
        data.info(id).dirty = true;
    });
  }
  bool parent(pending child, pending parent) {
    if (!state_ || child.owner_.lock() != state_ || parent.owner_.lock() != state_)
      return valid_ = false;
    links_.emplace_back(child.index_, parent.index_);
    return true;
  }
};
class command_buffer {
  friend class endpoint;
  friend class scheduler;
  struct command {
    std::shared_ptr<ticket::state> result;
    caors::unique_function<bool(storage&)> apply;
    bool transactional{};
  };
  std::vector<command> queue_;
  template <class F> ticket add(F&& fn) {
    auto result = std::make_shared<ticket::state>();
    queue_.push_back({result, caors::unique_function<bool(storage&)>{std::forward<F>(fn)}});
    return ticket{result};
  }
  void flush(storage& data, std::stop_token stop) {
    command_buffer batch;
    batch.queue_.swap(queue_);
    for (auto& op : batch.queue_) {
      if (stop.stop_requested())
        break;
      auto expected = outcome::pending;
      std::stop_callback cancel(stop, [t = ticket{op.result}]() noexcept { (void)t.cancel(); });
      if (op.transactional) {
        if (op.result->status.load() != outcome::pending)
          continue;
      } else if (!op.result->status.compare_exchange_strong(expected, outcome::applying))
        continue;
      struct finish {
        ticket::state& result;
        outcome final_status = outcome::rejected;
        ~finish() {
          auto before = outcome::applying;
          if (!result.status.compare_exchange_strong(before, final_status)) {
            before = outcome::pending;
            result.status.compare_exchange_strong(before, final_status);
          }
        }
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
        {result,
         caors::unique_function<bool(storage&)>{
             [batch = std::move(tx)](storage& data) mutable { return batch.run(data); }},
         true});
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
