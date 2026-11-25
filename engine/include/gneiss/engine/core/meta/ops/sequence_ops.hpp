// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/base/result.hpp>
#include <gneiss/engine/core/meta/ops/ops_fwd.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace gneiss::meta {
/** 专门化以适配自定义序列；size 和只读 at 或按值 get 必需，可写 at、set 及 resize/max_size/replace
 * 可选。元素地址仅借用。 replace(T&, const vector<element>&) 返回
 * error，负责整组校验，失败保持原集合。 */
template <class T> struct sequence_traits {
  static constexpr bool enabled = false;
};
/** 显式声明序列元素身份；未声明的序列不推测成员名。 */
template <class T> struct sequence_identity_traits {
  static constexpr bool enabled = false;
};
template <class T> struct indexed_sequence_traits {
  static constexpr bool enabled = true;
  using element = typename T::value_type;
  static std::size_t size(const T& v) { return v.size(); }
  static std::size_t max_size(const T& v)
    requires requires { v.max_size(); }
  {
    return v.max_size();
  }
  static const element* at(const T& v, std::size_t i) { return std::addressof(v[i]); }
  static element* at(T& v, std::size_t i) { return std::addressof(v[i]); }
};
template <class E, class A>
struct sequence_traits<std::vector<E, A>> : indexed_sequence_traits<std::vector<E, A>> {
  static void resize(std::vector<E, A>& v, std::size_t n)
    requires std::is_default_constructible_v<E>
  {
    v.resize(n);
  }
};
/** 位元素按索引取值和赋值，读取产生独立的 bool。 */
template <class A> struct sequence_traits<std::vector<bool, A>> {
  using sequence = std::vector<bool, A>;
  using element = bool;
  static constexpr bool enabled = true;
  static std::size_t size(const sequence& values) { return values.size(); }
  static std::size_t max_size(const sequence& values) { return values.max_size(); }
  static void resize(sequence& values, std::size_t size) { values.resize(size); }
  static bool get(const sequence& values, std::size_t index) { return values[index]; }
  static void set(sequence& values, std::size_t index, bool value) { values[index] = value; }
};
template <class E, std::size_t N>
struct sequence_traits<std::array<E, N>> : indexed_sequence_traits<std::array<E, N>> {
  static constexpr bool fixed_size = true;
};
struct sequence_ops {
  const type_ops& (*element)();
  std::size_t (*size)(const void*);
  const void* (*const_at)(const void*, std::size_t){};
  void* (*at)(void*, std::size_t){};
  void (*resize)(void*, std::size_t){};
  std::size_t (*max_size)(const void*){};
  bool fixed_size = false;
  guid (*identity)(const void*, std::size_t){};
  void (*read_construct)(const void*, std::size_t, void*){};
  error (*write)(void*, std::size_t, const void*){};
  error (*replace)(void*, const std::function<error(void*, const type_ops&)>&){};
};
namespace detail {
template <class T, class traits = sequence_traits<T>> const sequence_ops& sequence_ops_of() {
  using E = typename traits::element;
  static const sequence_ops table = [] {
    sequence_ops ops{};
    ops.element = &ops_of<E>;
    ops.size = [](const void* p) { return traits::size(*static_cast<const T*>(p)); };
    if constexpr (requires(const T& v) {
                    { traits::at(v, 0) } -> std::same_as<const E*>;
                  })
      ops.const_at = [](const void* p, std::size_t i) -> const void* {
        return traits::at(*static_cast<const T*>(p), i);
      };
    else {
      static_assert(std::same_as<decltype(traits::get(std::declval<const T&>(), 0)), E>);
      ops.read_construct = [](const void* p, std::size_t i, void* dst) {
        ::new (dst) E(traits::get(*static_cast<const T*>(p), i));
      };
    }
    if constexpr (requires(T& v, const E& value) { traits::set(v, 0, value); })
      ops.write = [](void* p, std::size_t i, const void* src) {
        auto& sequence = *static_cast<T*>(p);
        const auto& value = *static_cast<const E*>(src);
        if constexpr (std::is_void_v<decltype(traits::set(sequence, i, value))>) {
          traits::set(sequence, i, value);
          return error::success;
        } else {
          result<void> status = traits::set(sequence, i, value);
          return status ? error::success : status.error();
        }
      };
    if constexpr (requires(T& v) {
                    { traits::at(v, 0) } -> std::same_as<E*>;
                  })
      ops.at = [](void* p, std::size_t i) -> void* { return traits::at(*static_cast<T*>(p), i); };
    if constexpr (requires(T& v) { traits::resize(v, std::size_t{}); })
      ops.resize = [](void* p, std::size_t n) { traits::resize(*static_cast<T*>(p), n); };
    if constexpr (requires(const T& v) { traits::max_size(v); })
      ops.max_size = [](const void* p) { return traits::max_size(*static_cast<const T*>(p)); };
    if constexpr (sequence_identity_traits<T>::enabled)
      ops.identity = [](const void* p, std::size_t i) {
        return sequence_identity_traits<T>::identity(*traits::at(*static_cast<const T*>(p), i));
      };
    if constexpr (requires { traits::fixed_size; })
      ops.fixed_size = traits::fixed_size;
    if constexpr (requires(T& v, const std::vector<E>& values) {
                    { traits::replace(v, values) } -> std::same_as<error>;
                  })
      ops.replace = [](void* p, const std::function<error(void*, const type_ops&)>& initialize) {
        std::vector<E> candidate;
        auto status = initialize(&candidate, ops_of<std::vector<E>>());
        return status.failed() ? status : traits::replace(*static_cast<T*>(p), candidate);
      };
    return ops;
  }();
  return table;
}
}
}
