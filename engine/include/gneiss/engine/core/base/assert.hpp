// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

// Web 目标以 libc 终止并保留源码位置；锁定的桌面栈回溯库仅支持原生平台。
#if defined(__EMSCRIPTEN__)
#include <cstdio>
#include <cstdlib>
namespace gneiss::detail {
[[noreturn]] inline void web_assertion_failed(const char* expression, const char* file, int line,
                                              const char* arguments) noexcept {
  std::fprintf(stderr, "%s:%d: %s %s\n", file, line, expression, arguments);
  std::abort();
}
}
#define GNEISS_ASSERT(expr, ...)                                                                   \
  ((expr) ? static_cast<void>(0)                                                                   \
          : ::gneiss::detail::web_assertion_failed(#expr, __FILE__, __LINE__, #__VA_ARGS__))
#ifdef NDEBUG
#define GNEISS_DEBUG_ASSERT(...) static_cast<void>(0)
#else
#define GNEISS_DEBUG_ASSERT(...) GNEISS_ASSERT(__VA_ARGS__)
#endif
#define GNEISS_PANIC(...)                                                                          \
  ::gneiss::detail::web_assertion_failed("panic", __FILE__, __LINE__, #__VA_ARGS__)
#else
// 仅内部使用；目标需私有链接 gneiss_libassert。不要覆盖标准 assert 宏。
#include <libassert/assert.hpp>

// 不变量在所有配置检查；可恢复的输入错误仍返回 result/error。
#define GNEISS_ASSERT(...) LIBASSERT_ASSERT(__VA_ARGS__)
// Debug 检查，NDEBUG 时不求值；表达式与诊断参数均不得包含必要副作用。
#define GNEISS_DEBUG_ASSERT(...) LIBASSERT_DEBUG_ASSERT(__VA_ARGS__)
#define GNEISS_PANIC(...) LIBASSERT_PANIC(__VA_ARGS__)
#endif
