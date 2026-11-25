// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta::cap {
template <contract C> class type_capability_base;

/** 已校验的实例绑定。类型上下文随实例保活，目标对象仍由调用方持有。 */
template <contract C, bool Mutable> class type_capability_view_base {
  friend class type_capability_base<C>;
  basic_instance<Mutable> source_;
  const binding<C>* binding_{};

  type_capability_view_base(const basic_instance<Mutable>& source, const binding<C>& selected)
      : source_(source), binding_(&selected) {}

public:
  type_capability_view_base() = default;
  type_capability_view_base(const type_capability_view_base&) = default;
  type_capability_view_base& operator=(const type_capability_view_base&) = default;
  [[nodiscard]] explicit operator bool() const noexcept { return binding_ != nullptr; }
  [[nodiscard]] meta::type type() const noexcept { return source_.type(); }

protected:
  [[nodiscard]] const basic_instance<Mutable>& source() const noexcept { return source_; }
  [[nodiscard]] const binding<C>* selected_binding() const noexcept { return binding_; }
  /** 地址只在回调内有效；代理读取可能构造临时值。 */
  [[nodiscard]] error read(const std::function<error(const void*)>& consume) const {
    if (!binding_)
      return error::invalid_state;
    if constexpr (Mutable)
      return capability_access::read(source_.as_const(), consume);
    else
      return capability_access::read(source_, consume);
  }
  /** 直接实例就地修改；属性代理仅在回调成功后通过 setter 提交。 */
  [[nodiscard]] error edit(const std::function<error(void*)>& modify) const
    requires Mutable
  {
    return binding_ ? capability_access::edit(source_, modify) : error::invalid_state;
  }
};

/** 按 Contract 查找一次绑定。视图复用已查到的操作表及配置。 */
template <contract C> class type_capability_base {
  meta::type type_;
  const binding<C>* binding_{};

public:
  type_capability_base() = default;
  explicit type_capability_base(meta::type type)
      : type_(std::move(type)), binding_(capability_access::find<C>(type_)) {}
  type_capability_base(const type_capability_base&) = default;
  type_capability_base& operator=(const type_capability_base&) = default;
  [[nodiscard]] explicit operator bool() const noexcept { return binding_ != nullptr; }
  [[nodiscard]] meta::type type() const noexcept { return type_; }

  template <bool Mutable, class Contract = C>
    requires std::is_same_v<Contract, C> &&
             requires { typename Contract::template view_type<Mutable>; }
  [[nodiscard]] auto bind(const basic_instance<Mutable>& source) const
      -> result<typename Contract::template view_type<Mutable>> {
    if (!source.type())
      return error::invalid_state;
    if (!binding_)
      return error::unsupported;
    if (source.type() != type_)
      return error::invalid_argument;
    if (!capability_access::can_bind(source))
      return error::unsupported;
    return typename Contract::template view_type<Mutable>{
        type_capability_view_base<C, Mutable>{source, *binding_}};
  }

protected:
  [[nodiscard]] const binding<C>* selected_binding() const noexcept { return binding_; }
};
}
