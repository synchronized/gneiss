// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <cstddef>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/meta/access_mode.hpp>
#include <gneiss/engine/core/meta/cap/binding.hpp>
#include <gneiss/engine/core/meta/ops/ops_fwd.hpp>
#include <span>
#include <string_view>

namespace gneiss::meta::cap {
class variant_facade;
template <class T> struct variant_traits;
template <access_mode Access> class basic_variant_view;
struct variant_ops;

struct variant {
  using ops_type = variant_ops;
  using facade_type = variant_facade;
  template <class T> using traits_type = variant_traits<T>;
  template <access_mode Access> using view_type = basic_variant_view<Access>;
};
template <> inline constexpr bool has_native_slot<variant> = true;
using const_variant_view = basic_variant_view<access_mode::read_only>;
using variant_view = basic_variant_view<access_mode::read_write>;

struct variant_ops {
  using capability_type = variant;
  [[nodiscard]] constexpr bool valid() const noexcept {
    return !alternatives.empty() && valueless && index && const_get && get && select;
  }
  using alternative_type = const type_ops& (*)();
  std::span<const alternative_type> alternatives;
  std::span<const std::string_view> names;
  bool (*valueless)(const void*);
  std::size_t (*index)(const void*);
  const void* (*const_get)(const void*);
  void* (*get)(void*);
  error (*select)(void*, std::size_t);
};
}
