// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/type.hpp>

namespace gneiss::meta::cap {
template <contract C> class type_capability_base;

/** 已校验的实例绑定。类型上下文随实例保活，目标对象仍由调用方持有。 */
template <contract C, access_mode Access> class type_capability_view_base {
  friend class type_capability_base<C>;
  template <contract, access_mode> friend class type_capability_view_base;
  basic_instance<Access> source_;
  const binding<C>* binding_{};

  type_capability_view_base(const basic_instance<Access>& source, const binding<C>& selected)
      : source_(source), binding_(&selected) {}

public:
  static_assert(is_const_v<Access> || is_mutable_v<Access>);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  type_capability_view_base() = default;
  type_capability_view_base(const type_capability_view_base&) = default;
  type_capability_view_base& operator=(const type_capability_view_base&) = default;
  [[nodiscard]] bool valid() const noexcept { return binding_ != nullptr; }
  [[nodiscard]] explicit operator bool() const noexcept { return valid(); }
  [[nodiscard]] meta::type type() const noexcept { return source_.type(); }
  [[nodiscard]] basic_instance<Access> get_instance() const noexcept { return source_; }
  /** 降级为同一绑定的只读视图，沿用其配置与对象寿命。 */
  [[nodiscard]] auto as_const() const {
    using readonly_base = type_capability_view_base<C, access_mode::read_only>;
    using readonly_view = typename C::template view_type<access_mode::read_only>;
    return readonly_view{binding_ ? readonly_base{source_.as_const(), *binding_} : readonly_base{}};
  }

protected:
  [[nodiscard]] const basic_instance<Access>& source() const noexcept { return source_; }
  [[nodiscard]] const binding<C>* selected_binding() const noexcept { return binding_; }
  [[nodiscard]] const typename C::ops_type* ops() const noexcept {
    return binding_ ? &binding_->ops : nullptr;
  }
  /** 借用与实例相同寿命的对象地址。 */
  [[nodiscard]] auto data() const noexcept { return capability_access::data(source_); }
};

/** 按 Contract 查找一次绑定。视图复用已查到的操作表及配置。 */
template <contract C> class type_capability_base {
  meta::type type_;
  const binding<C>* binding_{};

public:
  using capability_type = C;
  using ops_type = typename C::ops_type;
  type_capability_base() = default;
  explicit type_capability_base(meta::type type)
      : type_(std::move(type)), binding_(capability_access::find<C>(type_)) {}
  type_capability_base(const type_capability_base&) = default;
  type_capability_base& operator=(const type_capability_base&) = default;
  [[nodiscard]] bool valid() const noexcept { return binding_ != nullptr; }
  [[nodiscard]] explicit operator bool() const noexcept { return valid(); }
  [[nodiscard]] meta::type type() const noexcept { return valid() ? type_ : meta::type{}; }

  template <access_mode Access, class Contract = C>
    requires std::is_same_v<Contract, C> &&
             requires { typename Contract::template view_type<Access>; } &&
             (!std::is_void_v<typename Contract::template view_type<Access>>)
  [[nodiscard]] auto bind(const basic_instance<Access>& source) const
      -> result<typename Contract::template view_type<Access>> {
    if (!source.type())
      return error::invalid_state;
    if (!binding_)
      return error::unsupported;
    if (source.type() != type_)
      return error::invalid_argument;
    if (!source)
      return error::unsupported;
    return typename Contract::template view_type<Access>{
        type_capability_view_base<C, Access>{source, *binding_}};
  }

protected:
  [[nodiscard]] const registry_ref& registry() const noexcept { return type_.registry(); }
  [[nodiscard]] const binding<C>* selected_binding() const noexcept { return binding_; }
  [[nodiscard]] const typename C::ops_type* ops() const noexcept {
    return binding_ ? &binding_->ops : nullptr;
  }
};
}
