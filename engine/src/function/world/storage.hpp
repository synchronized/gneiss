// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <atomic>
#include <caors/identity/guid.h>
#include <caors/math/transform.h>
#include <entt/entity/registry.hpp>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <thread>
#include <vector>

namespace gneiss::ecs {
// 运行时编码。空值不表示任何实体，非空仍须交给所属 World 验证。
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
enum class preservation { local, world };
struct stamp {
  entity_id entity;
  std::uint64_t instance, revision;
  bool operator==(const stamp&) const = default;
};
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
class storage {
  friend class transaction;
  friend class command_buffer;
  friend class scheduler;
  template <class...> friend class query;
  struct node {
    caors::guid scene;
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
  bool running_{}, closed_{}, editing_{};
  [[nodiscard]] bool idle() const noexcept {
    return std::this_thread::get_id() == owner_ && !running_ && !closed_ && !editing_;
  }
  struct guard {
    bool& flag;
    explicit guard(bool& f) : flag(f) { flag = true; }
    ~guard() { flag = false; }
  };
  entity_id wrap(entt::entity e) const { return entity_id{domain_ | entt::to_integral(e)}; }
  static entt::entity raw(entity_id id) {
    return static_cast<entt::entity>(static_cast<std::uint32_t>(id.value_));
  }
  bool valid(entity_id id) const;
  node& info(entity_id id) { return registry_.get<node>(raw(id)); }
  const node& info(entity_id id) const { return registry_.get<node>(raw(id)); }
  void erase(entity_id id);
  bool move(entity_id id, entity_id parent, caors::guid scene, preservation mode, bool transfer);
  std::optional<caors::mat4> compute(entity_id id) const;
  std::vector<entity_id> subtree(entity_id root) const;
  template <class T> static bool acceptable(const T& v) {
    if constexpr (std::is_same_v<T, caors::transform>) {
      auto norm = glm::dot(v.rotation, v.rotation);
      if (!std::isfinite(norm) || std::abs(norm - 1.f) > 1e-4f)
        return false;
      for (int i = 0; i < 3; ++i)
        if (!std::isfinite(v.translation[i]) || !std::isfinite(v.scale[i]))
          return false;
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
  storage& operator=(const storage&) = delete;
  [[nodiscard]] bool alive(entity_id id) const { return idle() && valid(id); }
  [[nodiscard]] entity_id create(caors::guid scene = {});
  bool destroy(entity_id id, bool recursive = false);
  bool destroy_members(caors::guid scene);
  [[nodiscard]] entity_id parent(entity_id id) const {
    return alive(id) ? info(id).parent : entity_id{};
  }
  [[nodiscard]] caors::guid scene(entity_id id) const {
    return alive(id) ? info(id).scene : caors::guid{};
  }
  [[nodiscard]] std::vector<entity_id> children(entity_id id) const {
    return alive(id) ? info(id).children : std::vector<entity_id>{};
  }
  bool reparent(entity_id id, entity_id parent, preservation mode = preservation::local);
  bool transfer(entity_id id, caors::guid scene, entity_id parent = {},
                preservation mode = preservation::local);
  bool propagate();
  [[nodiscard]] std::optional<caors::mat4> matrix(entity_id id) const;
  [[nodiscard]] std::uint64_t pose_revision(entity_id id) const {
    return alive(id) ? info(id).revision : 0;
  }
  template <class T> [[nodiscard]] std::optional<stamp> version(entity_id id) const {
    if (!alive(id))
      return {};
    auto* c = registry_.try_get<cell<T>>(raw(id));
    if (!c)
      return {};
    return stamp{id, c->instance, c->revision};
  }
  template <class T, class F> bool inspect(entity_id id, F&& fn) {
    if (!alive(id))
      return false;
    auto* c = std::as_const(registry_).try_get<cell<T>>(raw(id));
    if (!c)
      return false;
    guard lock(editing_);
    std::invoke(std::forward<F>(fn), std::as_const(c->value));
    return true;
  }
  template <class T> bool install(entity_id id, T value) {
    static_assert(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>);
    return emplace<T>(id, std::move(value));
  }
  // 不可移动组件使用 EnTT 原位删除策略，避免搬迁活对象。
  template <class T, class... A> bool emplace(entity_id id, A&&... args) {
    static_assert(!managed<T>, "带激活钩子的组件必须通过事务创建");
    return construct<T>(id, std::forward<A>(args)...);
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
    return true;
  }
  template <class T> bool remove(entity_id id) {
    if (!version<T>(id))
      return false;
    guard lock(editing_);
    registry_.remove<cell<T>>(raw(id));
    if constexpr (std::is_same_v<T, caors::transform>)
      const_cast<node&>(std::as_const(*this).info(id)).dirty = true;
    return true;
  }
};
}
