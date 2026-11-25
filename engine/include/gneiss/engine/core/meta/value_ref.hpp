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
  template <access_mode> friend class cap::basic_sequence_view;
  template <access_mode> friend class basic_value_ref;
  template <access_mode> friend class cap::basic_object_view;
  friend struct detail::instance_access;
  using target_type = basic_instance<Access>;

  explicit basic_value_ref(target_type target) noexcept
      : type_(std::move(target.type_)), address_(target.data_) {}
  basic_value_ref(meta::type type, const void* address, const property_ops* binding) noexcept
      : type_(std::move(type)), address_(address), binding_(binding) {}

  basic_value_ref(meta::type type, const void* host, const cap::sequence_ops* ops,
                  std::size_t index)
      : type_(std::move(type)), address_(host), sequence_(ops), index_(index) {}

  meta::type type_;
  const void* address_{};
  const property_ops* binding_{};
  const cap::sequence_ops* sequence_{};
  std::size_t index_{};
  bool in_range() const { return !sequence_ || index_ < sequence_->size(address_); }
  error read_construct(void* destination) const {
    if (!in_range())
      return error::not_found;
    if (sequence_ && sequence_->read_construct) {
      sequence_->read_construct(address_, index_, destination);
      return error::success;
    }
    if (binding_ && binding_->read_construct)
      return binding_->read_construct(binding_->state, address_, destination);
    return error::unsupported;
  }

public:
  static_assert(is_const_v<Access> || is_mutable_v<Access>);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  basic_value_ref() = default;
  /** 已有对象也是一个可直接访问的值位置。 */
  [[nodiscard]] static basic_value_ref from_instance(target_type target) noexcept {
    return basic_value_ref{std::move(target)};
  }
  [[nodiscard]] bool valid() const noexcept { return bool(type_) && address_; }
  [[nodiscard]] explicit operator bool() const noexcept { return valid(); }
  [[nodiscard]] meta::type type() const noexcept { return type_; }
  [[nodiscard]] const registry_ref& registry() const noexcept { return type_.registry_; }
  [[nodiscard]] const_value_ref as_const() const noexcept {
    if (sequence_)
      return const_value_ref{type_, address_, sequence_, index_};
    return const_value_ref{type_, address_, binding_};
  }

  [[nodiscard]] bool readable() const noexcept {
    if (sequence_)
      return sequence_->const_at || sequence_->read_construct;
    return *this && (!binding_ || binding_->const_borrow || binding_->read_construct);
  }
  [[nodiscard]] bool writable() const noexcept {
    if constexpr (!is_mutable)
      return false;
    else {
      if (!*this)
        return false;
      if (sequence_ && sequence_->write)
        return true;
      if (binding_ && binding_->write)
        return true;
      return type_.access_ && (type_.access_->copy_assign || type_.access_->values) &&
             (sequence_ ? sequence_->at != nullptr : !binding_ || binding_->borrow);
    }
  }
  [[nodiscard]] bool const_borrowable() const noexcept {
    return valid() &&
           (sequence_ ? sequence_->const_at != nullptr : !binding_ || binding_->const_borrow);
  }
  [[nodiscard]] bool borrowable() const noexcept {
    if constexpr (!is_mutable)
      return const_borrowable();
    else {
      return valid() &&
             (sequence_ ? sequence_->at && !sequence_->write : !binding_ || binding_->borrow);
    }
  }
  /** 稳定地址返回只读借用，按值 getter 返回拥有的原生值。 */
  [[nodiscard]] result<any> get() const {
    if (auto borrowed = try_borrow_const(); borrowed.type())
      return any::borrow(borrowed);
    return materialize();
  }

  /** 取得独立候选；按值 getter 的已有拥有值直接转移。 */
  [[nodiscard]] result<any> copy() const {
    auto current = get();
    if (!current || current->owns_value())
      return current;
    return current->clone();
  }
  template <class F>
  [[nodiscard]] result<void> modify_copy(F&& edit) const
    requires mutable_access<Access>
  {
    if (!valid())
      return error::invalid_state;
    if (!writable())
      return error::unsupported;
    auto value = copy();
    if (!value)
      return value.error();
    result<void> status = std::invoke(std::forward<F>(edit), value->try_borrow());
    if (!status)
      return status.error();
    return set(value->try_borrow_const());
  }
  template <class F>
  [[nodiscard]] result<void> modify(F&& edit) const
    requires mutable_access<Access>
  {
    if (auto object = try_borrow())
      return std::invoke(std::forward<F>(edit), object);
    return modify_copy(std::forward<F>(edit));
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

  /** 权限不足或缺少真实地址时返回空借用。带 setter 的属性只有显式允许可写借用时才能就地修改。 */
  [[nodiscard]] target_type try_borrow() const {
    if constexpr (!is_mutable_v<Access>)
      return try_borrow_const();
    else {
      if (!*this || (binding_ && !binding_->borrow))
        return {};
      auto* host = const_cast<void*>(address_);
      if (sequence_) {
        if (!in_range() || !sequence_->at || sequence_->write)
          return {};
        auto* data = sequence_->at(host, index_);
        return data ? target_type{type_, data} : target_type{};
      }
      auto* data = binding_ ? binding_->borrow(binding_->state, host) : host;
      return data ? target_type{type_, data} : target_type{};
    }
  }
  [[nodiscard]] const_instance try_borrow_const() const {
    if (!*this || (binding_ && !binding_->const_borrow))
      return {};
    if (sequence_) {
      if (!in_range() || !sequence_->const_at)
        return {};
      const auto* data = sequence_->const_at(address_, index_);
      return data ? const_instance{type_, data} : const_instance{};
    }
    const auto* data = binding_ ? binding_->const_borrow(binding_->state, address_) : address_;
    return data ? const_instance{type_, data} : const_instance{};
  }

private:
  [[nodiscard]] GNEISS_META_API result<any> materialize() const;
};
}
