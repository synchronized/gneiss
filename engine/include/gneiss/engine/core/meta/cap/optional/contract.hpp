// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/access_mode.hpp>
#include <gneiss/engine/core/meta/cap/binding.hpp>
#include <gneiss/engine/core/meta/ops/ops_fwd.hpp>

namespace gneiss::meta::cap {
class optional_facade;
template <class T> struct optional_traits;
template <access_mode Access> class basic_optional_view;
struct optional_ops;

struct optional {
  using ops_type = optional_ops;
  using facade_type = optional_facade;
  template <class T> using traits_type = optional_traits<T>;
  template <access_mode Access> using view_type = basic_optional_view<Access>;
};
template <> inline constexpr bool has_native_slot<optional> = true;
using const_optional_view = basic_optional_view<access_mode::read_only>;
using optional_view = basic_optional_view<access_mode::read_write>;

struct optional_ops {
  using capability_type = optional;
  [[nodiscard]] constexpr bool valid() const noexcept { return element && has_value && const_get; }
  const type_ops& (*element)();
  bool (*has_value)(const void*);
  const void* (*const_get)(const void*);
  void* (*get)(void*);
  void (*reset)(void*);
  void (*ensure)(void*){};
};
}
