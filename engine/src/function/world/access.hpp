// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "function/world/commands.hpp"
#include <typeindex>

namespace gneiss::ecs {
enum class phase { fixed, update };
enum class affinity { game, worker };
struct options {
  phase stage{phase::update};
  affinity thread{affinity::game};
  bool exclusive{};
  std::size_t grain{};
};
struct frame_time {
  phase stage;
  std::uint64_t tick;
  double delta;
};
namespace detail {
enum class domain { component, membership, resource, service, event };
using key = std::pair<domain, std::type_index>;
struct access {
  std::map<key, bool> keys;
  bool exclusive{};
  template <class T> void declare(domain d) {
    auto& write = keys[{d, typeid(T)}];
    write = write || !std::is_const_v<T>;
  }
};
struct batch {
  virtual ~batch() = default;
  virtual void append(batch& other) = 0;
};
template <class T> struct events final : batch {
  std::vector<T> values;
  void append(batch& other) override {
    auto& source = static_cast<events&>(other).values;
    values.insert(values.end(), std::make_move_iterator(source.begin()),
                  std::make_move_iterator(source.end()));
  }
};
using mailbox = std::map<std::type_index, std::unique_ptr<batch>>;
using bindings = std::map<key, std::shared_ptr<void>>;
struct output {
  command_buffer commands;
  mailbox sent;
  bool success{};
};
struct scope {
  std::thread::id owner = std::this_thread::get_id();
  bool good = true;
};
struct invocation {
private:
  friend class gneiss::ecs::scheduler;
  invocation(storage& d, const bindings& b, const mailbox& m, output& o, frame_time f,
             std::span<const entt::entity> ids, bool split)
      : data(d), objects(b), published(m), out(o), time(f), slice(ids), partitioned(split) {}

public:
  ~invocation() { lifetime->good = false; }
  storage& data;
  const bindings& objects;
  const mailbox& published;
  output& out;
  frame_time time;
  std::span<const entt::entity> slice;
  bool partitioned;
  std::shared_ptr<scope> lifetime = std::make_shared<scope>();
};
class borrow {
  std::weak_ptr<scope> lifetime_;

protected:
  explicit borrow(invocation& call) : lifetime_(call.lifetime) {}
  bool valid() const {
    auto token = lifetime_.lock();
    return token && token->owner == std::this_thread::get_id() && token->good;
  }
};
}
// 参数只在本次同步调用及其执行线程有效。分片系统的随机访问也受范围限制。
template <class... T> class query : private detail::borrow {
  static_assert(sizeof...(T) > 0);
  detail::invocation* call_;
  static auto view(const storage& data) {
    return data.registry_.view<typename storage::cell<std::remove_const_t<T>>...>();
  }
  template <class U> U& field(entity_id id) {
    auto& data = call_->data;
    using C = typename storage::cell<std::remove_const_t<U>>;
    auto& c = std::as_const(data.registry_).get<C>(storage::raw(id));
    if constexpr (std::is_const_v<U>)
      return c.value;
    else {
      auto& writable = const_cast<C&>(c);
      data.touch(id, writable);
      return writable.value;
    }
  }
  template <class F> bool visit(entt::entity e, F& fn) {
    auto id = call_->data.wrap(e);
    if constexpr ((std::is_same_v<T, caors::transform> || ...)) {
      auto candidate = field<const caors::transform>(id);
      auto get = [&]<class U>() -> U& {
        if constexpr (std::is_same_v<U, caors::transform>)
          return candidate;
        else
          return field<U>(id);
      };
      std::invoke(fn, id, get.template operator()<T>()...);
      if (!storage::acceptable(candidate))
        return call_->lifetime->good = false;
      field<caors::transform>(id) = candidate;
    } else
      std::invoke(fn, id, field<T>(id)...);
    return true;
  }

public:
  explicit query(detail::invocation& call) : borrow(call), call_(&call) {}

private:
  friend class scheduler;
  template <class...> friend class system_context;
  static void prepare(storage& data, detail::access& permissions) {
    (data.registry_.storage<typename storage::cell<std::remove_const_t<T>>>(), ...);
    (permissions.declare<const T>(detail::domain::membership), ...);
    (permissions.declare<T>(detail::domain::component), ...);
  }
  static std::vector<entt::entity> match(const storage& data) {
    auto v = view(data);
    return {v.begin(), v.end()};
  }

public:
  template <class F> bool each(F&& fn) {
    if (!valid())
      return false;
    if (call_->partitioned) {
      for (auto e : call_->slice)
        if (!visit(e, fn))
          return false;
    } else
      for (auto e : view(call_->data))
        if (!visit(e, fn))
          return false;
    return true;
  }
  template <class F> bool at(entity_id id, F&& fn) {
    if (!valid() || !call_->data.valid(id))
      return false;
    auto e = storage::raw(id);
    if (call_->partitioned && std::ranges::find(call_->slice, e) == call_->slice.end())
      return false;
    return view(call_->data).contains(e) && visit(e, fn);
  }
};
// 显式声明按组件类型归一化，只允许缩小写权限。借用实体继承同一个执行域。
template <class... T> class entity_ref {
  query<T...> access_;
  entity_id id_;

public:
  entity_ref(query<T...> access, entity_id id) : access_(access), id_(id) {}
  template <class F> bool visit(F&& fn) { return access_.at(id_, std::forward<F>(fn)); }
};
template <class... T> class system_context : private detail::borrow {
  friend class scheduler;
  detail::invocation* call_;
  static void prepare(storage& data, detail::access& permissions) {
    query<T...>::prepare(data, permissions);
  }
  template <class U>
  static constexpr bool permitted =
      ((std::is_same_v<T, U> || std::is_same_v<T, std::remove_const_t<U>>) || ...);

public:
  explicit system_context(detail::invocation& call) : borrow(call), call_(&call) {}
  template <class... U>
    requires(permitted<U> && ...)
  std::optional<query<U...>> view() const {
    if (!valid())
      return {};
    return query<U...>{*call_};
  }
  template <class... U>
    requires(permitted<U> && ...)
  std::optional<entity_ref<U...>> entity(entity_id id) const {
    auto q = view<U...>();
    if (!q)
      return {};
    return entity_ref<U...>{*q, id};
  }
};
template <class T, detail::domain D> class binding : private detail::borrow {
  T* value_;

public:
  explicit binding(detail::invocation& call)
      : borrow(call), value_(static_cast<T*>(call.objects.at({D, typeid(T)}).get())) {}
  static void prepare(storage&, detail::access& permissions) { permissions.declare<T>(D); }
  template <class F> bool use(F&& fn) const {
    if (!valid())
      return false;
    std::invoke(std::forward<F>(fn), *value_);
    return true;
  }
};
template <class T> using resource = binding<T, detail::domain::resource>;
template <class T> using service = binding<T, detail::domain::service>;
template <class T> class reader : private detail::borrow {
  const detail::mailbox* inbox_;

public:
  explicit reader(detail::invocation& call) : borrow(call), inbox_(&call.published) {}
  static void prepare(storage&, detail::access& permissions) {
    permissions.declare<const T>(detail::domain::event);
  }
  template <class F> bool each(F&& fn) const {
    if (!valid())
      return false;
    auto it = inbox_->find(typeid(T));
    if (it != inbox_->end())
      for (auto& v : static_cast<const detail::events<T>&>(*it->second).values)
        std::invoke(fn, v);
    return true;
  }
};
template <class T> class writer : private detail::borrow {
  detail::mailbox* out_;

public:
  explicit writer(detail::invocation& call) : borrow(call), out_(&call.out.sent) {}
  static void prepare(storage&, detail::access& permissions) {
    permissions.declare<T>(detail::domain::event);
  }
  bool send(T value) {
    if (!valid())
      return false;
    auto& slot = (*out_)[typeid(T)];
    if (!slot)
      slot = std::make_unique<detail::events<T>>();
    static_cast<detail::events<T>&>(*slot).values.emplace_back(std::move(value));
    return true;
  }
};
}
