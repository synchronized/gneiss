// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/execution/executor_lane.h>
#include <gneiss/function/ecs/endpoint.h>
#include <stop_token>

namespace gneiss {
class application;
class world_runtime;
}
namespace gneiss::ecs {
class workers {
  friend class scheduler;
  friend class gneiss::application;
  caors::executor_lane* create_lane(caors::executor_lane_options options);
  struct impl;
  std::unique_ptr<impl> pool_;

public:
  explicit workers(std::size_t count);
  ~workers();
  [[nodiscard]] bool enabled() const;
};
enum class failure { none, dependency, missing_binding, submission, system, transform, stopped };
class scheduler final : public storage {
  friend class gneiss::world_runtime;
  friend struct storage::guard;
  struct system {
    std::type_index type;
    options config;
    detail::access permissions;
    std::vector<entt::entity> (*match)(const storage&){};
    std::function<bool(detail::invocation&)> update;
    std::function<void()> shutdown;
  };
  std::stop_token stop_;
  endpoint requests_{std::make_shared<endpoint::inbox>()};
  std::stop_callback<endpoint::shutdown> cancel_{stop_, endpoint::shutdown{requests_.state_}};
  guard* playing_{};
  bool busy() const noexcept { return running_ || editing_ || playing_; }
  detail::bindings objects_;
  std::shared_ptr<workers> workers_;
  std::map<phase, detail::mailbox> messages_;
  detail::publications fixed_events_, update_events_;
  std::size_t unpublished_{};
  void discard_events() noexcept {
    detail::publications dropped;
    for (auto* pending : {&fixed_events_, &update_events_}) {
      for (auto& item : *pending)
        unpublished_ += item.count;
      dropped.splice(dropped.end(), *pending);
    }
  }
  std::vector<system> systems_;
  std::vector<std::pair<std::type_index, std::type_index>> edges_;
  struct wave {
    phase stage;
    std::vector<std::size_t> indices;
  };
  std::vector<wave> plan_;
  bool changed_{true};
  failure error_{};
  explicit scheduler(std::stop_token stop) : stop_(stop) {}
  bool ready() const {
    return at_structural_boundary() && error_ == failure::none && !stop_.stop_requested();
  }
  bool fail(failure reason) {
    error_ = reason;
    endpoint::shutdown{requests_.state_}();
    discard_events();
    return false;
  }
  bool compile();
  bool execute(frame_time time);
  bool run(std::uint64_t tick, std::uint32_t steps, double fixed, double delta) noexcept;
  void close() noexcept;
  template <class... T> static constexpr bool supported(query<T...>*) { return true; }
  template <class... T> static constexpr bool supported(system_context<T...>*) { return true; }
  template <class T> static constexpr bool supported(resource<T>*) { return true; }
  template <class T> static constexpr bool supported(service<T>*) { return true; }
  template <class T> static constexpr bool supported(reader<T>*) { return true; }
  template <class T> static constexpr bool supported(writer<T>*) { return true; }
  template <class P> static decltype(auto) argument(detail::invocation& call) {
    if constexpr (std::is_same_v<P, command_buffer&>)
      return (call.out.commands);
    else if constexpr (std::is_same_v<P, frame_time>)
      return call.time;
    else
      return P(call);
  }
  template <class P>
  static constexpr bool is_query = requires(const storage& data) { P::match(data); };
  template <class... T> static constexpr bool explicit_access(system_context<T...>*) {
    return true;
  }
  static constexpr bool explicit_access(...) { return false; }
  template <class P> void prepare(system& entry) {
    if constexpr (!std::is_same_v<P, command_buffer&> && !std::is_same_v<P, frame_time>) {
      static_assert(supported(static_cast<P*>(nullptr)));
      P::prepare(*this, entry.permissions);
      if constexpr (requires { P::match(*this); })
        entry.match = &P::match;
    }
  }
  template <class S, class R, class... P>
  bool bind(system& entry, std::shared_ptr<S> object, R (S::*)(P...)) {
    if (entry.config.grain)
      return false;
    return model<S, R, P...>(entry, object);
  }
  template <class S, class R, class... P>
  bool bind(system& entry, std::shared_ptr<S> object, R (S::*)(P...) const) {
    if (entry.config.grain) {
      constexpr int count = (0 + ... + int(is_query<P>));
      if (count != 1 || entry.config.thread != affinity::worker ||
          (explicit_access(static_cast<std::remove_reference_t<P>*>(nullptr)) || ...))
        return false;
    }
    return model<S, R, P...>(entry, object);
  }
  template <class S, class R, class... P> bool model(system& entry, std::shared_ptr<S> object) {
    static_assert(std::is_same_v<R, bool> || std::is_void_v<R>);
    (prepare<P>(entry), ...);
    auto& access = entry.permissions;
    access.exclusive = entry.config.exclusive || access.keys.empty();
    if (entry.config.grain) {
      if (access.exclusive)
        return false;
      for (auto& [key, write] : access.keys)
        if (key.first == detail::domain::service ||
            (write && key.first == detail::domain::resource))
          return false;
    }
    entry.update = [object]([[maybe_unused]] detail::invocation& call) {
      if constexpr (std::is_void_v<R>) {
        object->update(argument<P>(call)...);
        return true;
      } else
        return object->update(argument<P>(call)...);
    };
    entry.shutdown = [object]() noexcept {
      if constexpr (requires { object->shutdown(); }) {
        static_assert(noexcept(object->shutdown()));
        object->shutdown();
      }
    };
    if constexpr (requires { object->initialize(); }) {
      if constexpr (std::is_void_v<decltype(object->initialize())>)
        object->initialize();
      else if (!object->initialize())
        return false;
    }
    return true;
  }

public:
  /// 当前是否可在系统执行、组件借用及命令回放之外修改结构。查询不预留窗口。
  [[nodiscard]] bool at_structural_boundary() const noexcept { return idle() && !playing_; }
  [[nodiscard]] endpoint requests() const { return requests_; }
  ~scheduler() { close(); }
  [[nodiscard]] failure last_failure() const { return error_; }
  [[nodiscard]] std::size_t unpublished_events() const { return unpublished_; }
  bool commit(command_buffer& buffer) {
    if (!ready())
      return false;
    guard playback(playing_);
    buffer.flush(*this, stop_, update_events_);
    return propagate();
  }
  bool use_workers(std::shared_ptr<workers> pool) {
    if (!ready())
      return false;
    workers_ = std::move(pool);
    return true;
  }
  template <class T, class... A> bool provide(A&&... args) {
    if (!ready())
      return false;
    guard lock(editing_);
    detail::key key{detail::domain::resource, typeid(T)};
    if (objects_.contains(key))
      return false;
    objects_.emplace(key, std::make_shared<T>(std::forward<A>(args)...));
    changed_ = true;
    return true;
  }
  // 服务由外部宿主持有，须活过 World。
  template <class T> bool attach(T& value) {
    if (!ready())
      return false;
    changed_ = true;
    return objects_
        .emplace(detail::key{detail::domain::service, typeid(T)},
                 std::shared_ptr<void>(&value, [](void*) {}))
        .second;
  }
  template <class S, class... A> bool add(options config = {}, A&&... args) {
    if (!ready())
      return false;
    for (auto& s : systems_)
      if (s.type == typeid(S))
        return false;
    guard lock(editing_);
    systems_.reserve(systems_.size() + 1);
    system entry{typeid(S), config, {}, nullptr, {}, {}};
    if (!bind(entry, std::make_shared<S>(std::forward<A>(args)...), &S::update))
      return false;
    systems_.push_back(std::move(entry));
    changed_ = true;
    return true;
  }
  template <class S, class Before> bool after() {
    if (!ready())
      return false;
    edges_.emplace_back(typeid(Before), typeid(S));
    changed_ = true;
    return true;
  }
};
}
