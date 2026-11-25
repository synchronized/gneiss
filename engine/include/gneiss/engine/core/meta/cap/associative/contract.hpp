// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <cstddef>
#include <gneiss/engine/core/meta/access_mode.hpp>
#include <gneiss/engine/core/meta/cap/binding.hpp>
#include <gneiss/engine/core/meta/ops/ops_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace gneiss::meta::cap {
class associative_facade;
template <class T> struct associative_traits;
template <access_mode Access> class basic_associative_view;
struct associative_ops;

struct associative {
  using ops_type = associative_ops;
  using facade_type = associative_facade;
  template <class T> using traits_type = associative_traits<T>;
  template <access_mode Access> using view_type = basic_associative_view<Access>;
};
template <> inline constexpr bool has_native_slot<associative> = true;
using const_associative_view = basic_associative_view<access_mode::read_only>;
using associative_view = basic_associative_view<access_mode::read_write>;

struct associative_ops {
  using capability_type = associative;
  [[nodiscard]] constexpr bool valid() const noexcept {
    return element && size && keys && const_find;
  }
  const type_ops& (*element)();
  std::size_t (*size)(const void*);
  std::vector<std::string> (*keys)(const void*);
  const void* (*const_find)(const void*, std::string_view);
  void* (*find)(void*, std::string_view){};
  void* (*insert)(void*, std::string_view){};
  bool (*erase)(void*, std::string_view){};
  void (*clear)(void*){};
};
}
