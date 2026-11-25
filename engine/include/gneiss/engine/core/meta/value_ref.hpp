// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/any.hpp>

namespace gneiss::meta {
/** 绑定的值位置。保活类型与属性记录，宿主对象由调用方保活。 */
template <bool Mutable> class basic_value_ref {
  friend class property;
  friend struct detail::instance_access;
  using target_type = basic_instance<Mutable>;

  explicit basic_value_ref(target_type target) noexcept : target_(std::move(target)) {}
  target_type target_;

public:
  basic_value_ref() = default;
  [[nodiscard]] explicit operator bool() const noexcept { return bool(type()); }
  [[nodiscard]] meta::type type() const noexcept { return target_.type(); }

  /** 稳定地址返回只读借用，按值 getter 返回拥有的原生值。 */
  [[nodiscard]] result<any> get() const {
    auto target = target_.as_const();
    if (auto borrowed = any::borrow(target))
      return borrowed;
    return any::materialize(target);
  }

  /** 整体写入，保留类型匹配检查与 setter 的错误。 */
  [[nodiscard]] error set(const const_instance& value) const
    requires Mutable
  {
    return *this && value.type() ? target_.assign(value) : error::invalid_state;
  }

  [[nodiscard]] error set(const gneiss::value& value) const
    requires Mutable
  {
    return *this ? target_.assign(value) : error::invalid_state;
  }

  /** 权限不足或缺少真实地址时返回空借用。可写借用不会绕过 setter。 */
  [[nodiscard]] target_type try_borrow() const noexcept { return target_.borrow_object(); }
  [[nodiscard]] const_instance try_borrow_const() const noexcept {
    return target_.as_const().borrow_object();
  }
};
}
