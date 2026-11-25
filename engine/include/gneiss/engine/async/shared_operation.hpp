// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/async/task.hpp>
#include <gneiss/engine/core/base/result.hpp>
#include <list>
#include <stop_token>

namespace gneiss::async {
/** 同一执行器上的一次生产、多次等待。T 可以复制；每个等待者独立取得结果。
 * 启动、等待、释放等待者和请求 stop 均须在所属线程执行。获准的生产任务保活到终态。 */
template <std::copy_constructible T> class shared_operation {
  struct waiter;
  struct state {
    std::optional<result<T>> outcome;
    std::list<waiter*> waiters;
    bool started{};
  };
  struct waiter {
    state& shared;
    std::stop_token token;
    std::coroutine_handle<> caller{};
    typename std::list<waiter*>::iterator position;
    bool cancelled{};
    struct cancel {
      waiter* target;
      void operator()() const noexcept {
        if (!target->shared.outcome && target->caller) {
          target->cancelled = true;
          target->wake();
        }
      }
    };
    std::optional<std::stop_callback<cancel>> callback;
    waiter(state& owner, std::stop_token stop)
        : shared(owner), token(std::move(stop)), cancelled(token.stop_requested()) {}
    waiter(const waiter&) = delete;
    ~waiter() {
      if (caller)
        shared.waiters.erase(position);
    }
    bool await_ready() const noexcept { return cancelled || shared.outcome.has_value(); }
    void await_suspend(std::coroutine_handle<> handle) {
      position = shared.waiters.insert(shared.waiters.end(), this);
      caller = handle;
      callback.emplace(token, cancel{this});
    }
    result<T> await_resume() const {
      if (cancelled)
        return error::cancelled;
      return *shared.outcome;
    }
    void wake() noexcept {
      shared.waiters.erase(position);
      std::exchange(caller, {}).resume();
    }
  };
  // 根帧持有完成状态和子任务。最后一个等待者离开后仍由生产任务自行收尾。
  struct producer {
    struct promise_type {
      producer get_return_object() const noexcept { return {}; }
      std::suspend_never initial_suspend() const noexcept { return {}; }
      std::suspend_never final_suspend() const noexcept { return {}; }
      void return_void() const noexcept {}
      void unhandled_exception() const noexcept { std::terminate(); }
    };
  };
  static producer run(std::shared_ptr<state> owner, task<result<T>> job) {
    try {
      owner->outcome.emplace(co_await std::move(job));
    } catch (const std::bad_alloc&) {
      owner->outcome.emplace(error::out_of_memory);
    } catch (...) {
      owner->outcome.emplace(error::internal);
    }
    while (!owner->waiters.empty())
      owner->waiters.front()->wake();
  }
  static task<result<T>> observe(std::shared_ptr<state> owner, std::stop_token token) {
    co_return co_await waiter{*owner, std::move(token)};
  }
  std::shared_ptr<state> state_ = std::make_shared<state>();

public:
  [[nodiscard]] bool ready() const noexcept { return state_->outcome.has_value(); }
  [[nodiscard]] error status() const noexcept {
    if (!ready())
      return error::not_ready;
    return *state_->outcome ? error::success : state_->outcome->error();
  }
  /** 开始生产；重复启动返回 invalid_state。同步完成的任务同样保留其结果。 */
  [[nodiscard]] error start(task<result<T>> job) const {
    const auto owner = state_;
    if (owner->started)
      return error::invalid_state;
    owner->started = true;
    try {
      run(owner, std::move(job));
    } catch (const std::bad_alloc&) {
      owner->outcome.emplace(error::out_of_memory);
      while (!owner->waiters.empty())
        owner->waiters.front()->wake();
      return error::out_of_memory;
    }
    return error::success;
  }
  [[nodiscard]] task<result<T>> wait(std::stop_token token = {}) const {
    return observe(state_, std::move(token));
  }
};
}
