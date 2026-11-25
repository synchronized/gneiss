// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/ref.hpp>
#include <gneiss/engine/core/meta/access_mode.hpp>
#include <gneiss/engine/core/meta/cap/binding.hpp>
#include <gneiss/engine/core/meta/ops/ops_fwd.hpp>
#include <gneiss/engine/core/meta/registry_fwd.hpp>

namespace gneiss::meta {
class type;
class object;
}

namespace gneiss::meta::cap {
class reference_facade;
template <class T> struct reference_traits;
template <access_mode Access> class basic_reference_view;
struct reference_ops;

struct reference {
  using ops_type = reference_ops;
  using facade_type = reference_facade;
  template <class T> using traits_type = reference_traits<T>;
  template <access_mode Access> using view_type = basic_reference_view<Access>;
};
template <> inline constexpr bool has_native_slot<reference> = true;
using const_reference_view = basic_reference_view<access_mode::read_only>;
using reference_view = basic_reference_view<access_mode::read_write>;

/** 仅适配引擎 ref；get 借用地址，owner 返回保活强引用，不接管裸指针。 */
struct reference_ops {
  using capability_type = reference;
  [[nodiscard]] constexpr bool valid() const noexcept {
    return element && const_get && owner && set && reset && dynamic_type;
  }
  const type_ops& (*element)();
  const void* (*const_get)(const void*);
  void* (*get)(void*){};
  ref<const void> (*owner)(const void*){};
  void (*set)(void*, const ref<void>&){};
  void (*reset)(void*){};
  meta::type (*dynamic_type)(const registry_ref&, const void*){};
  /** 仅可变 meta::object 引用支持 value 传递；不移除目标 const。 */
  ref<meta::object> (*read_object)(const void*){};
  error (*write_object)(void*, const ref<meta::object>&){};
};
}
