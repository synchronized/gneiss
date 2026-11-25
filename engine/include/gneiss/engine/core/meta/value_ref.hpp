// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/any.hpp>
#include <gneiss/engine/core/meta/ops/property_ops.hpp>

namespace gneiss::meta {
/** 绑定的值位置。保活类型与属性记录，宿主对象由调用方保活。 */
template <access_mode Access> class basic_value_ref {
  friend class property;
  friend class any;
  template <access_mode> friend class basic_value_ref;
  template <access_mode> friend class basic_object_view;
  friend struct detail::instance_access;
  using target_type = basic_instance<Access>;

  explicit basic_value_ref(target_type target) noexcept
      : type_(std::move(target.type_)), address_(target.data_) {}
  basic_value_ref(meta::type type, const void* address, const property_ops* binding) noexcept
      : type_(std::move(type)), address_(address), binding_(binding) {}

  meta::type type_;
  const void* address_{};
  const property_ops* binding_{};

public:
  static_assert(is_const_v<Access> || is_mutable_v<Access>);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  basic_value_ref() = default;
  /** 已有对象也是一个可直接访问的值位置。 */
  [[nodiscard]] static basic_value_ref from_instance(target_type target) noexcept {
    return basic_value_ref{std::move(target)};
  }
  [[nodiscard]] explicit operator bool() const noexcept { return bool(type_) && address_; }
  [[nodiscard]] meta::type type() const noexcept { return type_; }
  [[nodiscard]] const registry_ref& registry() const noexcept { return type_.registry_; }
  [[nodiscard]] const_value_ref as_const() const noexcept {
    return const_value_ref{type_, address_, binding_};
  }

  /** 稳定地址返回只读借用，按值 getter 返回拥有的原生值。 */
  [[nodiscard]] result<any> get() const {
    if (auto borrowed = try_borrow_const(); borrowed.type())
      return any::borrow(borrowed);
    return materialize();
  }

  [[nodiscard]] GNEISS_META_API result<gneiss::value> read_value() const;

  /** 整体写入，保留类型匹配检查与 setter 的错误。 */
  [[nodiscard]] GNEISS_META_API error set(const const_instance&) const
    requires mutable_access<Access>;

  [[nodiscard]] GNEISS_META_API error set(const gneiss::value&) const
    requires mutable_access<Access>;
  template <class T>
    requires(mutable_access<Access> &&
             detail::reflected_value_kind<std::remove_cv_t<T>>() != value_kind::invalid)
  [[nodiscard]] error set(const T& value) const {
    return set(detail::scalar_value(value));
  }

  /** 权限不足或缺少真实地址时返回空借用。可写借用不会绕过 setter。 */
  [[nodiscard]] target_type try_borrow() const {
    if constexpr (!is_mutable_v<Access>)
      return try_borrow_const();
    else {
      if (!*this || (binding_ && (!binding_->borrow || binding_->write)))
        return {};
      auto* host = const_cast<void*>(address_);
      auto* data = binding_ ? binding_->borrow(binding_->state, host) : host;
      return data ? target_type{type_, data} : target_type{};
    }
  }
  [[nodiscard]] const_instance try_borrow_const() const {
    if (!*this || (binding_ && !binding_->const_borrow))
      return {};
    const auto* data = binding_ ? binding_->const_borrow(binding_->state, address_) : address_;
    return data ? const_instance{type_, data} : const_instance{};
  }

private:
  [[nodiscard]] GNEISS_META_API result<any> materialize() const;
};
}
