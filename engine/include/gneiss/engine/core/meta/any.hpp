// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta {
/** 原生反射值。可以拥有对象或显式借用；析构不写回属性。 */
class any final {
public:
  any() noexcept = default;
  any(const any&) = delete;
  any& operator=(const any&) = delete;
  GNEISS_META_API any(any&&) noexcept;
  GNEISS_META_API any& operator=(any&&) noexcept;
  GNEISS_META_API ~any();

  /** 借用实际可寻址的值，保留访问权限。无地址时返回空值。 */
  [[nodiscard]] static GNEISS_META_API any borrow(const instance&) noexcept;
  [[nodiscard]] static GNEISS_META_API any borrow(const const_instance&) noexcept;
  /** 按值 getter 直接构造拥有值。已存在的值使用原生复制构造。 */
  [[nodiscard]] static GNEISS_META_API result<any> materialize(const const_instance&);
  /** 创建独立的拥有值，使用底层 C++ 类型本身的复制语义。 */
  [[nodiscard]] GNEISS_META_API result<any> clone() const;

  [[nodiscard]] explicit operator bool() const noexcept { return value_.data_ != nullptr; }
  [[nodiscard]] bool owns_value() const noexcept { return owned_ops_ != nullptr; }
  [[nodiscard]] meta::type type() const noexcept { return value_.type(); }

  /** 借出值，空值或权限不足时返回空实例。借用期间须保持值及其宿主有效。 */
  [[nodiscard]] GNEISS_META_API instance try_borrow() & noexcept;
  [[nodiscard]] const_instance try_borrow() const& noexcept { return value_; }
  [[nodiscard]] const_instance try_borrow_const() const& noexcept { return value_; }
  instance try_borrow() && = delete;
  const_instance try_borrow() const&& = delete;
  const_instance try_borrow_const() const&& = delete;
  GNEISS_META_API void reset() noexcept;

private:
  template <bool> friend class basic_value_ref;
  [[nodiscard]] static result<any> materialize(const const_value_ref&, const const_instance&);
  const_instance value_;
  const type_ops* owned_ops_{};
  bool writable_{};
};
}
