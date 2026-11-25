// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/instance.hpp>

#include <cstdint>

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

  [[nodiscard]] explicit operator bool() const noexcept { return mode_ != mode::empty; }
  [[nodiscard]] access_mode access() const noexcept {
    return mode_ == mode::heap_owned || mode_ == mode::borrowed ? access_mode::read_write
                                                                : access_mode::read_only;
  }
  [[nodiscard]] bool owns_value() const noexcept { return mode_ == mode::heap_owned; }
  [[nodiscard]] meta::type type() const noexcept { return type_; }

  /** 借出值，空值或权限不足时返回空实例。借用期间须保持值及其宿主有效。 */
  [[nodiscard]] GNEISS_META_API instance try_borrow() & noexcept;
  [[nodiscard]] const_instance try_borrow() const& noexcept { return try_borrow_const(); }
  [[nodiscard]] const_instance try_borrow_const() const& noexcept { return {type_, address_}; }
  instance try_borrow() && = delete;
  const_instance try_borrow() const&& = delete;
  const_instance try_borrow_const() const&& = delete;
  GNEISS_META_API void reset() noexcept;

private:
  template <access_mode> friend class basic_value_ref;
  [[nodiscard]] static result<any> materialize(const const_value_ref&, const const_instance&);

  enum class mode : std::uint8_t { empty, heap_owned, borrowed, const_borrowed };
  any(meta::type type, const void* address, mode storage) noexcept
      : type_(std::move(type)), address_(address), mode_(storage) {}

  meta::type type_;
  const void* address_{};
  mode mode_{mode::empty};
};
}
