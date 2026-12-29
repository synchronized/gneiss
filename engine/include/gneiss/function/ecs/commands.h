// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/core/unique_function.h>
#include <gneiss/function/ecs/detail/storage.h>
#include <gneiss/function/ecs/events.h>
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
    std::vector<stamp> installed;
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
  [[nodiscard]] std::optional<stamp> installed(std::size_t index) const {
    if (status() != outcome::committed || index >= result_->installed.size())
      return {};
    return result_->installed[index];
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
    std::type_index type;
    caors::unique_function<bool(storage&, entity_id)> apply;
    std::optional<stamp> (*track)(const storage&, entity_id){};
    bool (*activate)(storage&, entity_id){};
    void (*undo)(storage&, entity_id) noexcept {};
  };
  std::shared_ptr<ticket::state> state_ = std::make_shared<ticket::state>();
  std::vector<caors::guid> groups_;
  std::vector<step> steps_;
  detail::publications events_;
  std::vector<std::pair<std::size_t, std::size_t>> links_;
  struct change {
    stamp expected;
    bool (*valid)(const storage&, stamp);
    caors::unique_function<void(storage&) noexcept> commit;
    caors::unique_function<bool(storage&, change&)> prepare{};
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
  template <class T>
  bool update(stamp expected, typename component_traits<T>::description description) {
    using traits = component_traits<T>;
    if (!stage<T>(expected, [](storage&) noexcept {}))
      return false;
    auto& item = changes_.back();
    item.prepare = decltype(item.prepare){
        [id = expected.entity, d = std::move(description)](storage& data, change& op) {
          storage::guard lock(data.editing_);
          auto& c = data.registry_.get<storage::cell<T>>(storage::raw(id));
          auto pending_value = traits::prepare_update(std::as_const(c.value), d);
          if (!pending_value)
            return false;
          op.commit = decltype(op.commit){
              [id, v = std::move(*pending_value)](storage& target) mutable noexcept {
                auto& current = target.registry_.get<storage::cell<T>>(storage::raw(id));
                static_assert(noexcept(traits::commit_update(current.value, std::move(v))));
                traits::commit_update(current.value, std::move(v));
                target.touch(id, current);
                target.notify({id, change_record::kind::write, typeid(T)});
              }};
          return true;
        }};
    return true;
  }
  caors::guid retiring_{};
  caors::unique_function<bool()> drained_{};
  bool valid_{true};
  bool run(storage& data) {
    if (!valid_ || (groups_.empty() && changes_.empty()))
      return false;
    std::vector<entity_id> retired;
    if (retiring_) {
      if ((drained_ && !drained_()) || groups_.empty() || !changes_.empty() ||
          std::ranges::find(groups_, retiring_) != groups_.end())
        return false;
      retired = data.members(retiring_);
      if (retired.empty())
        return false;
    }
    auto& ids = state_->created;
    ids.reserve(groups_.size());
    struct cleanup {
      storage& data;
      std::vector<entity_id>& ids;
      std::vector<step>& steps;
      std::vector<change>& changes;
      std::size_t attempted{};
      bool committed{};
      ~cleanup() {
        if (committed)
          return;
        // 所有边均在候选集合内部，逐一回收无需再分配遍历队列。
        storage::guard lock(data.editing_);
        while (attempted) {
          auto& op = steps[--attempted];
          if (op.undo)
            op.undo(data, ids[op.target]);
        }
        for (auto it = changes.rbegin(); it != changes.rend(); ++it)
          if (it->prepare)
            it->commit = {};
        for (auto it = ids.rbegin(); it != ids.rend(); ++it)
          data.erase(*it, false);
      }
    } rollback{data, ids, steps_, changes_};
    for (auto group : groups_) {
      auto id = data.allocate(group);
      if (!id)
        return false;
      ids.push_back(id);
    }
    for (auto& op : steps_) {
      auto id = ids[op.target];
      if (!op.apply(data, id))
        return false;
      if (op.track) {
        auto installed = op.track(data, id);
        if (!installed)
          return false;
        state_->installed.push_back(*installed);
      }
    }
    for (auto [child, parent] : links_)
      if (!data.reparent(ids[child], ids[parent]))
        return false;
    for (auto& item : changes_) {
      if (!item.valid(data, item.expected) || (item.prepare && !item.prepare(data, item)))
        return false;
    }
    // 替换时必须先验证整棵候选树的矩阵，避免乘积溢出时旧实例已销毁。
    if (retiring_ && !data.propagate(false))
      return false;
    // 先完成所有可失败的准备，再按安装顺序激活。失败的当前项也必须补偿。
    {
      storage::guard lock(data.editing_);
      for (auto& op : steps_) {
        if (state_->status.load() != outcome::pending)
          return false;
        ++rollback.attempted;
        if (op.activate && !op.activate(data, ids[op.target]))
          return false;
      }
    }
    for (auto& item : changes_)
      if (!item.valid(data, item.expected))
        return false;
    auto expected = outcome::pending;
    if (!state_->status.compare_exchange_strong(expected, outcome::applying))
      return false;
    storage::guard lock(data.editing_);
    // 只有通过最后一次取消竞争的候选才可对外发布。此后各提交步骤均不得失败。
    for (auto id : ids)
      data.notify({id, change_record::kind::create});
    for (const auto& op : steps_)
      data.notify({ids[op.target], change_record::kind::install, op.type});
    for (auto& item : changes_)
      item.commit(data);
    for (auto it = retired.rbegin(); it != retired.rend(); ++it)
      data.erase(*it);
    rollback.committed = true;
    return true;
  }

public:
  // 限新建事务，旧成员在激活成功且取消窗口关闭后统一移除。
  void replace_group(caors::guid previous, caors::unique_function<bool()> drained = {}) {
    drained_ = std::move(drained);
    if (!previous || retiring_)
      valid_ = false;
    retiring_ = previous;
  }
  class pending {
    friend class transaction;
    std::weak_ptr<ticket::state> owner_;
    std::size_t index_;
    pending(const std::shared_ptr<ticket::state>& owner, std::size_t index)
        : owner_(owner), index_(index) {}
  };
  template <class E> void emit(E event) {
    if (events_.empty())
      events_.emplace_back();
    auto& slot = events_.front().payload[typeid(E)];
    if (!slot)
      slot = std::make_unique<detail::events<E>>();
    static_cast<detail::events<E>&>(*slot).values.push_back(std::move(event));
    ++events_.front().count;
  }
  [[nodiscard]] pending create(caors::guid group = {}) {
    groups_.push_back(group);
    return {state_, groups_.size() - 1};
  }
  template <class T, class... A> bool emplace(pending id, A... args) {
    if (id.owner_.lock() != state_ || !state_)
      return valid_ = false;
    steps_.push_back(
        {id.index_, typeid(T),
         caors::unique_function<bool(storage&, entity_id)>{
             [values = std::make_tuple(std::move(args)...)](storage& data,
                                                            entity_id target) mutable {
               return std::apply(
                   [&](auto&&... v) { return data.construct<T>(target, std::move(v)...); },
                   std::move(values));
             }}});
    if constexpr (managed<T>) {
      static_assert(component_traits<T>::isolated_activation, "可观察的外部副作用不能进入原子批次");
      auto& op = steps_.back();
      op.activate = [](storage& data, entity_id target) {
        auto& c = data.registry_.get<storage::cell<T>>(storage::raw(target));
        c.active = true;
        return component_traits<T>::activate(c.value);
      };
      op.undo = [](storage& data, entity_id target) noexcept {
        data.registry_.get<storage::cell<T>>(storage::raw(target)).deactivate();
      };
    }
    return true;
  }
  template <class T> bool install(pending id, T value) { return emplace<T>(id, std::move(value)); }
  template <class T> bool replace(stamp expected, T value) {
    static_assert(!managed<T> && std::is_nothrow_move_assignable_v<T>);
    if (!storage::acceptable(value))
      return valid_ = false;
    return stage<T>(expected,
                    [id = expected.entity, v = std::move(value)](storage& data) mutable noexcept {
                      auto& c = data.registry_.get<storage::cell<T>>(storage::raw(id));
                      c.value = std::move(v);
                      data.touch(id, c);
                      data.notify({id, change_record::kind::write, typeid(T)});
                    });
  }
  template <class T> bool remove(stamp expected) {
    return stage<T>(expected, [id = expected.entity](storage& data) noexcept {
      data.registry_.remove<storage::cell<T>>(storage::raw(id));
      data.notify({id, change_record::kind::remove, typeid(T)});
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
  friend class entity_store;
  struct command {
    std::shared_ptr<ticket::state> result;
    caors::unique_function<bool(storage&)> apply;
    bool transactional{};
    detail::publications events{};
  };
  std::vector<command> queue_;
  template <class F> ticket add(F&& fn) {
    auto result = std::make_shared<ticket::state>();
    queue_.push_back({result, caors::unique_function<bool(storage&)>{std::forward<F>(fn)}});
    return ticket{result};
  }
  void flush(storage& data, std::stop_token stop, detail::publications& events) {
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
      if (op.apply(data)) {
        events.splice(events.end(), op.events);
        completion.final_status = outcome::committed;
      }
    }
  }

public:
  command_buffer() = default;
  [[nodiscard]] bool empty() const noexcept { return queue_.empty(); }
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
    auto events = std::move(tx.events_);
    queue_.push_back(
        {result,
         caors::unique_function<bool(storage&)>{
             [batch = std::move(tx)](storage& data) mutable { return batch.run(data); }},
         true, std::move(events)});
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
  ticket transfer(entity_id id, caors::guid group, entity_id parent = {},
                  reparent_mode mode = reparent_mode::local) {
    return add([=](storage& d) { return d.transfer(id, group, parent, mode); });
  }
  ticket reparent(entity_id id, entity_id parent, reparent_mode mode = reparent_mode::local) {
    return add([=](storage& d) { return d.reparent(id, parent, mode); });
  }
};
}
