// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/instance.hpp>
#include <gneiss/engine/core/meta/ops/type_ops.hpp>

#include <cstdint>

namespace gneiss::meta {
enum class any_storage_kind : std::uint8_t { empty, owned, borrowed, const_borrowed };
/** 原生反射值。可以拥有对象或显式借用；析构不写回属性。 */
class any final {
public:
  any() noexcept = default;
  any(const any&) = delete;
  any& operator=(const any&) = delete;
  GNEISS_META_API any(any&&) noexcept;
  GNEISS_META_API any& operator=(any&&) noexcept;
  GNEISS_META_API ~any();

  /** 在最终存储中直接构造原生值。构造异常沿调用边界传播。 */
  template <class T, class... Args>
    requires(std::is_object_v<T> && !std::is_array_v<T> && std::same_as<T, std::remove_cv_t<T>> &&
             std::constructible_from<T, Args...>)
  [[nodiscard]] static result<any> make(const registry_ref& registry, Args&&... args) {
    return construct(detail::resolve_type(registry, detail::ops_of<T>()), [&](void* dst) {
      std::construct_at(static_cast<T*>(dst), std::forward<Args>(args)...);
      return error::success;
    });
  }
  /** 工厂须精确返回 T 纯右值，原地构造支持不可移动的对象。 */
  template <class T, class F>
    requires(std::is_object_v<T> && std::same_as<T, std::remove_cv_t<T>> &&
             std::same_as<std::invoke_result_t<F>, T>)
  [[nodiscard]] static result<any> generate(const registry_ref& registry, F&& factory) {
    return construct(detail::resolve_type(registry, detail::ops_of<T>()), [&](void* dst) {
      ::new (dst) T(std::invoke(std::forward<F>(factory)));
      return error::success;
    });
  }

  /** 借用实际可寻址的值，保留访问权限。无地址时返回空值。 */
  [[nodiscard]] static GNEISS_META_API any borrow(const instance&) noexcept;
  [[nodiscard]] static GNEISS_META_API any borrow(const const_instance&) noexcept;
  /** 按值 getter 直接构造拥有值。已存在的值使用原生复制构造。 */
  [[nodiscard]] static GNEISS_META_API result<any> materialize(const const_instance&);
  /** 创建独立的拥有值，使用底层 C++ 类型本身的复制语义。 */
  [[nodiscard]] GNEISS_META_API result<any> clone() const;

  [[nodiscard]] bool valid() const noexcept { return mode_ != mode::empty; }
  [[nodiscard]] explicit operator bool() const noexcept { return valid(); }
  [[nodiscard]] bool owns_value() const noexcept {
    return mode_ == mode::inline_owned || mode_ == mode::heap_owned;
  }
  [[nodiscard]] bool is_mutable() const noexcept { return owns_value() || mode_ == mode::borrowed; }
  [[nodiscard]] access_mode access() const noexcept {
    return is_mutable() ? access_mode::read_write : access_mode::read_only;
  }
  [[nodiscard]] any_storage_kind storage_kind() const noexcept {
    if (owns_value())
      return any_storage_kind::owned;
    if (!valid())
      return any_storage_kind::empty;
    return is_mutable() ? any_storage_kind::borrowed : any_storage_kind::const_borrowed;
  }
  [[nodiscard]] bool borrowable() noexcept { return is_mutable(); }
  [[nodiscard]] bool borrowable() const noexcept { return valid(); }
  [[nodiscard]] bool const_borrowable() const noexcept { return valid(); }
  template <class T> [[nodiscard]] T* try_cast() & noexcept {
    return try_borrow().template try_cast<T>();
  }
  template <class T> [[nodiscard]] const T* try_cast() const& noexcept {
    return try_borrow_const().template try_cast<T>();
  }
  template <class T> [[nodiscard]] const T* try_cast_const() const& noexcept {
    return try_cast<T>();
  }
  template <class T> T* try_cast() && = delete;
  template <class T> const T* try_cast() const&& = delete;
  template <class T> const T* try_cast_const() const&& = delete;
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

  template <class F> static result<any> construct(meta::type type, F&& factory) {
    return construct(std::move(type), &factory, [](void* ctx, void* dst) {
      return (*static_cast<std::remove_reference_t<F>*>(ctx))(dst);
    });
  }
  static GNEISS_META_API result<any> construct(meta::type, void*, error (*)(void*, void*));
  void take(any&) noexcept;
  enum class mode : std::uint8_t { empty, inline_owned, heap_owned, borrowed, const_borrowed };
  any(meta::type type, const void* address, mode storage) noexcept
      : type_(std::move(type)), address_(address), mode_(storage) {}

  alignas(std::max_align_t) std::byte buffer_[32];
  meta::type type_;
  const void* address_{};
  mode mode_{mode::empty};
};
}
