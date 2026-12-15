// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

#include <coroutine>
#include <exception>
#include <optional>
#include <stdexcept>
#include <utility>

namespace gneiss::async {
namespace detail {
template <class T> struct task_result {
  std::optional<T> value;
  template <class U> void return_value(U&& result) { value.emplace(std::forward<U>(result)); }
  T take() { return std::move(*value); }
};
template <> struct task_result<void> {
  void return_void() noexcept {}
  void take() noexcept {}
};
} // namespace detail

/** 惰性单消费者协程。移动转移帧所有权，co_await 右值时才启动。
 * 等待者拥有子帧，须在其恢复所用执行上下文中释放。异常在等待点重新抛出。 */
template <class T> class [[nodiscard]] task final {
public:
  struct promise_type;
  using handle_type = std::coroutine_handle<promise_type>;

  struct promise_type : detail::task_result<T> {
    std::exception_ptr exception;
    std::coroutine_handle<> continuation;
    task get_return_object() noexcept { return task{handle_type::from_promise(*this)}; }
    std::suspend_always initial_suspend() const noexcept { return {}; }
    struct final_awaiter : std::suspend_always {
      std::coroutine_handle<> await_suspend(handle_type frame) const noexcept {
        return frame.promise().continuation;
      }
    };
    final_awaiter final_suspend() const noexcept { return {}; }
    void unhandled_exception() noexcept { exception = std::current_exception(); }
  };

  task(task&& other) noexcept : frame_(std::exchange(other.frame_, {})) {}
  task& operator=(task&& other) noexcept {
    task replacement(std::move(other));
    std::swap(frame_, replacement.frame_);
    return *this;
  }
  ~task() {
    if (frame_)
      frame_.destroy();
  }

  class awaiter {
  public:
    explicit awaiter(handle_type frame) noexcept : frame_(frame) {}
    awaiter(const awaiter&) = delete;
    ~awaiter() {
      if (frame_)
        frame_.destroy();
    }
    bool await_ready() const noexcept { return !frame_; }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> caller) const noexcept {
      frame_.promise().continuation = caller;
      return frame_;
    }
    T await_resume() const {
      if (!frame_)
        throw std::logic_error("等待已被消费的任务");
      if (frame_.promise().exception)
        std::rethrow_exception(frame_.promise().exception);
      return frame_.promise().take();
    }

  private:
    handle_type frame_;
  };
  awaiter operator co_await() && noexcept { return awaiter{std::exchange(frame_, {})}; }

private:
  explicit task(handle_type frame) noexcept : frame_(frame) {}
  handle_type frame_;
};
} // namespace gneiss::async
