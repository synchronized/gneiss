// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <functional>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/meta/cap/binding.hpp>
#include <gneiss/engine/core/meta/ops/ops_fwd.hpp>

namespace gneiss::meta::cap {
struct representation_ops;
template <class T> struct representation_traits;
class representation_facade;

/** 类型级表示转换。编码与解码在调用期间借用实际值。 */
struct representation {
  using ops_type = representation_ops;
  using facade_type = representation_facade;
  template <class T> using traits_type = representation_traits<T>;
};
template <> inline constexpr bool has_native_slot<representation> = true;

/** 回调中的地址仅在调用期间有效；转换不修改已有实例，也不依赖注册数据。 */
struct representation_ops {
  using const_visitor = std::function<error(const void*, const type_ops&)>;
  using visitor = std::function<error(void*, const type_ops&)>;
  error (*encode)(const void*, const const_visitor&);
  error (*decode)(const visitor& read, const visitor& consume);
  [[nodiscard]] constexpr bool valid() const noexcept { return encode && decode; }
};
}
