// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <atomic>
#include <caors/identity/guid.h>
#include <entt/entity/registry.hpp>
#include <functional>
#include <gneiss/function/ecs/entity.h>
#include <gneiss/infrastructure/math/detail/pose.h>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <typeindex>
#include <vector>

namespace gneiss::ecs {
// 特化须在首次使用该组件前可见。仅带激活钩子的组件需要额外状态。
template <class T> struct component_traits {
  using description = T;
};
template <class T>
inline constexpr bool managed = requires(T& v) { component_traits<T>::activate(v); };
class command_buffer;
class scheduler;
template <class...> class query;
template <class...> class system_context;
/// Game 域的已提交变化。字段写访问保守标脏，姿态在整轮传播成功后交付。
struct change_record {
  enum class kind { create, install, remove, destroy, write, pose };
  entity_id entity;
  kind action;
  std::type_index component{typeid(void)};
};

/// 单个观察者持有的有界收件箱。仅在结构边界读取并在接管后清空。溢出须重建完整基线。
class change_batch {
  friend class storage;
  std::vector<change_record> records_;
  std::size_t limit_;
  bool lost_{};
  void push(change_record change) noexcept {
    if (records_.size() < limit_)
      records_.push_back(change);
    else
      lost_ = true;
  }

public:
  explicit change_batch(std::size_t limit) : limit_(limit) { records_.reserve(limit); }
  change_batch(const change_batch&) = delete;
  [[nodiscard]] std::span<const change_record> records() const { return records_; }
  [[nodiscard]] bool overflowed() const { return lost_; }
  void clear() noexcept {
    records_.clear();
    lost_ = false;
  }
};

class storage {
  friend class transaction;
  friend class command_buffer;
  friend class scheduler;
  friend class entity_store;
  template <class...> friend class query;
  struct node {
    caors::guid group;
    entity_id parent;
    std::vector<entity_id> children;
    caors::mat4 matrix{1};
    std::uint64_t revision{};
    bool dirty{true};
  };
  // EnTT 只移动正常构造的对象。安装标记与值同槽，移除后再次安装使用新标记。
  template <class T> struct cell {
    std::uint64_t instance, revision;
    T value;
    static constexpr bool in_place_delete =
        managed<T> || !std::is_move_constructible_v<T> || !std::is_move_assignable_v<T>;
    struct empty {};
#if defined(_MSC_VER)
    [[msvc::no_unique_address]]
#else
    [[no_unique_address]]
#endif
    std::conditional_t<managed<T>, bool, empty> active{};
    cell(cell&&)
      requires(!managed<T>)
    = default;
    cell& operator=(cell&&)
      requires(!managed<T>)
    = default;
    void deactivate() noexcept {
      if constexpr (managed<T>) {
        static_assert(noexcept(component_traits<T>::deactivate(value)));
        if (std::exchange(active, false))
          component_traits<T>::deactivate(value);
      }
    }
    ~cell() { deactivate(); }
    template <class... A>
    explicit cell(std::uint64_t identity, std::uint64_t revision_in, A&&... args)
        : instance(identity), revision(revision_in), value(std::forward<A>(args)...) {}
  };
  entt::registry registry_;
  const std::thread::id owner_ = std::this_thread::get_id();
  const std::uint64_t domain_;
  std::uint64_t serial_{};
  struct guard {
    guard*& active;
    scheduler* deferred_close{};
    explicit guard(guard*& slot) : active(slot) { active = this; }
    guard(const guard&) = delete;
    ~guard();
  };
  guard* running_{};
  guard* editing_{};
  bool closed_{};
  [[nodiscard]] bool idle() const noexcept {
    return std::this_thread::get_id() == owner_ && !running_ && !closed_ && !editing_;
  }
  entity_id wrap(entt::entity e) const { return entity_id{domain_ | entt::to_integral(e)}; }
  static entt::entity raw(entity_id id) {
    return static_cast<entt::entity>(static_cast<std::uint32_t>(id.value_));
  }
  bool valid(entity_id id) const;
  node& info(entity_id id) { return registry_.get<node>(raw(id)); }
  const node& info(entity_id id) const { return registry_.get<node>(raw(id)); }
  bool poses_ready_{};
  std::weak_ptr<change_batch> changes_;
  void notify(change_record record) noexcept {
    if (record.action == change_record::kind::create ||
        record.component == typeid(caors::transform))
      poses_ready_ = false;
    if (auto target = changes_.lock())
      target->push(record);
  }
  entity_id allocate(caors::guid group);
  void erase(entity_id id, bool publish = true);
  std::vector<entity_id> members(caors::guid group);
  bool propagate(bool publish);
  bool move(entity_id id, entity_id parent, caors::guid group, reparent_mode mode, bool transfer);
  std::optional<caors::mat4> compute(entity_id id) const;
  std::vector<entity_id> subtree(entity_id root) const;
  template <class T> static bool acceptable(const T& v) {
    if constexpr (std::is_same_v<T, caors::transform>) {
      return valid_pose(v);
    }
    return true;
  }
  template <class T> void touch(entity_id id, cell<T>& c) {
    ++c.revision;
    if constexpr (std::is_same_v<T, caors::transform>)
      const_cast<node&>(std::as_const(*this).info(id)).dirty = true;
  }

private:
  storage();
  ~storage() = default;
  void close_storage() noexcept { closed_ = true; }

public:
  storage(const storage&) = delete;
  /// 在 Game 域注册唯一的变化接收方。调用方释放最后一份引用即解除，ECS 不保留积压。
  [[nodiscard]] std::shared_ptr<change_batch> observe_changes(std::size_t limit) {
    if (!idle() || !limit || !changes_.expired())
      return {};
    auto batch = std::make_shared<change_batch>(limit);
    changes_ = batch;
    return batch;
  }
  storage& operator=(const storage&) = delete;
  [[nodiscard]] bool alive(entity_id id) const { return idle() && valid(id); }
  [[nodiscard]] entity_id create(caors::guid group = {});
  bool destroy(entity_id id, bool recursive = false);
  bool destroy_group(caors::guid group);
  [[nodiscard]] entity_id parent(entity_id id) const {
    return alive(id) ? info(id).parent : entity_id{};
  }
  [[nodiscard]] caors::guid group(entity_id id) const {
    return alive(id) ? info(id).group : caors::guid{};
  }
  [[nodiscard]] std::vector<entity_id> children(entity_id id) const {
    return alive(id) ? info(id).children : std::vector<entity_id>{};
  }
  bool reparent(entity_id id, entity_id parent, reparent_mode mode = reparent_mode::local);
  bool transfer(entity_id id, caors::guid group, entity_id parent = {},
                reparent_mode mode = reparent_mode::local);
  /// 仅在结构边界查询。未传播的父级变化也会阻止增量读取。
  [[nodiscard]] bool poses_ready() const { return idle() && poses_ready_; }
  bool propagate();
  [[nodiscard]] std::optional<caors::mat4> matrix(entity_id id) const;
  [[nodiscard]] std::uint64_t pose_revision(entity_id id) const {
    return alive(id) ? info(id).revision : 0;
  }
  template <class T> [[nodiscard]] std::optional<stamp> version(entity_id id) const {
    if (!alive(id))
      return {};
    auto* stored = registry_.try_get<cell<T>>(raw(id));
    if (!stored)
      return {};
    return stamp{id, stored->instance, stored->revision};
  }
  template <class T, class F> bool inspect(entity_id id, F&& fn) {
    if (!alive(id))
      return false;
    auto* stored = std::as_const(registry_).try_get<cell<T>>(raw(id));
    if (!stored)
      return false;
    guard lock(editing_);
    std::invoke(std::forward<F>(fn), std::as_const(stored->value));
    return true;
  }
  template <class T> bool install(entity_id id, T value) {
    static_assert(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>);
    return emplace<T>(id, std::move(value));
  }
  // 不可移动组件使用 EnTT 原位删除策略，避免搬迁活对象。
  template <class T, class... A> bool emplace(entity_id id, A&&... args) {
    static_assert(!managed<T>, "带激活钩子的组件必须通过事务创建");
    if (!construct<T>(id, std::forward<A>(args)...))
      return false;
    notify({id, change_record::kind::install, typeid(T)});
    return true;
  }

private:
  template <class T, class... A> bool construct(entity_id id, A&&... args) {
    static_assert(std::is_same_v<T, std::remove_cvref_t<T>>);
    static_assert(
        !std::is_move_constructible_v<T> || !std::is_move_assignable_v<T> ||
        (std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>));
    if (!alive(id) || registry_.all_of<cell<T>>(raw(id)) || serial_ == UINT64_MAX)
      return false;
    guard lock(editing_);
    auto& c = registry_.emplace<cell<T>>(raw(id), ++serial_, 0u, std::forward<A>(args)...);
    if (!acceptable(c.value)) {
      registry_.remove<cell<T>>(raw(id));
      return false;
    }
    touch(id, c);
    return true;
  }

public:
  template <class T> bool replace(stamp expected, T value) {
    static_assert(!managed<T>, "已激活组件须通过准备更新保留运行态");
    if (version<T>(expected.entity) != expected || !acceptable(value))
      return false;
    static_assert(std::is_nothrow_move_assignable_v<T>);
    guard lock(editing_);
    auto& c = registry_.get<cell<T>>(raw(expected.entity));
    c.value = std::move(value);
    touch(expected.entity, c);
    notify({expected.entity, change_record::kind::write, typeid(T)});
    return true;
  }
  template <class T> bool remove(entity_id id) {
    if (!version<T>(id))
      return false;
    guard lock(editing_);
    registry_.remove<cell<T>>(raw(id));
    notify({id, change_record::kind::remove, typeid(T)});
    if constexpr (std::is_same_v<T, caors::transform>)
      const_cast<node&>(std::as_const(*this).info(id)).dirty = true;
    return true;
  }
};
}
