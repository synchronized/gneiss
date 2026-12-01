// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <coroutine>
#include <exception>

namespace gneiss::tests {
// 测试宿主持有根帧，可以在 IO 已接受、所属线程尚未分发时释放等待者。
struct coroutine_root {
  struct promise_type {
    coroutine_root get_return_object() {
      return coroutine_root{std::coroutine_handle<promise_type>::from_promise(*this)};
    }
    std::suspend_never initial_suspend() noexcept { return {}; }
    std::suspend_always final_suspend() noexcept { return {}; }
    void return_void() noexcept {}
    void unhandled_exception() noexcept { std::terminate(); }
  };
  explicit coroutine_root(std::coroutine_handle<promise_type> frame) : frame(frame) {}
  coroutine_root(const coroutine_root&) = delete;
  ~coroutine_root() { frame.destroy(); }
  std::coroutine_handle<promise_type> frame;
};

}
