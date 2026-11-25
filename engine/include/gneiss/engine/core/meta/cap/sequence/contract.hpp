// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <cstddef>
#include <functional>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/meta/access_mode.hpp>
#include <gneiss/engine/core/meta/cap/binding.hpp>
#include <gneiss/engine/core/meta/ops/ops_fwd.hpp>

namespace gneiss::meta::cap {
struct sequence_ops;
template <class T> struct sequence_traits;
class sequence_facade;
template <access_mode Access> class basic_sequence_view;

/** 具有逻辑元素的序列。元素地址与写入权限由模型决定。 */
struct sequence {
  using ops_type = sequence_ops;
  using facade_type = sequence_facade;
  template <class T> using traits_type = sequence_traits<T>;
  template <access_mode Access> using view_type = basic_sequence_view<Access>;
};
template <> inline constexpr bool has_native_slot<sequence> = true;

using const_sequence_view = basic_sequence_view<access_mode::read_only>;
using sequence_view = basic_sequence_view<access_mode::read_write>;

struct sequence_ops {
  using capability_type = sequence;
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
  [[nodiscard]] constexpr bool valid() const noexcept {
    return element && size && (const_at || read_construct);
  }
};
}
