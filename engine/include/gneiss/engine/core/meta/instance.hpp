// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/meta/export.hpp>

#include <gneiss/engine/core/meta/ops/type_ops.hpp>
#include <gneiss/engine/core/meta/registry.hpp>

#include <functional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace gneiss::meta {
namespace detail {
struct instance_access;
}
template <access_mode Access> class basic_sequence_view;
using const_sequence_view = basic_sequence_view<access_mode::read_only>;
using sequence_view = basic_sequence_view<access_mode::read_write>;
template <access_mode Access> class basic_associative_view;
using const_associative_view = basic_associative_view<access_mode::read_only>;
using associative_view = basic_associative_view<access_mode::read_write>;
template <access_mode Access> class basic_optional_view;
using const_optional_view = basic_optional_view<access_mode::read_only>;
using optional_view = basic_optional_view<access_mode::read_write>;
template <access_mode Access> class basic_reference_view;
using const_reference_view = basic_reference_view<access_mode::read_only>;
using reference_view = basic_reference_view<access_mode::read_write>;
template <access_mode Access> class basic_variant_view;
using const_variant_view = basic_variant_view<access_mode::read_only>;
using variant_view = basic_variant_view<access_mode::read_write>;
/** 真实对象借用。Access 在编译期限定写入能力；目标对象由调用方保活。 */
template <access_mode Access> class basic_instance {
  using pointer = access_pointer_t<void, Access>;

public:
  static_assert(is_const_v<Access> || is_mutable_v<Access>);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  basic_instance() = default;
  [[nodiscard]] bool valid() const noexcept { return bool(type_) && data_; }
  [[nodiscard]] explicit operator bool() const noexcept { return valid(); }
  [[nodiscard]] pointer data() const noexcept {
    return static_cast<pointer>(const_cast<void*>(data_));
  }
  template <class T>
    requires(std::is_object_v<T> && std::same_as<T, std::remove_cv_t<T>>)
  [[nodiscard]] access_pointer_t<T, Access> try_cast() const noexcept {
    return valid() && type_.id() == runtime_type_of<T>()
               ? static_cast<access_pointer_t<T, Access>>(data())
               : nullptr;
  }
  operator const_instance() const noexcept
    requires mutable_access<Access>
  {
    return as_const();
  }

  [[nodiscard]] const registry_ref& registry() const noexcept { return type_.registry_; }
  [[nodiscard]] meta::type type() const noexcept { return type_; }
  /** 从已解析类型借用对象；支持无 C++ ID 的动态描述，调用方保证地址与描述匹配。
   * 空地址返回 invalid_argument；空类型或非对象类型返回 not_found，不隐式解析类型。 */
  static GNEISS_META_API result<basic_instance> from_object(meta::type, pointer);
  [[nodiscard]] const_instance as_const() const noexcept;
  /** 要求有效实例及存活借用；不支持的类型返回 unsupported，非法标量内容返回
   * invalid_argument；getter 的可恢复失败原样返回。空对象强引用是合法值。 */
  [[nodiscard]] GNEISS_META_API result<value> read_value() const;
  [[nodiscard]] GNEISS_META_API result<pointer> object_data() const noexcept;
  /** 查询能力并绑定本实例；返回类型保留当前只读/可写属性。 */
  template <class Capability>
    requires requires(const basic_instance& source) {
      source.type().template capability<Capability>().bind(source);
    }
  [[nodiscard]] auto capability() const {
    return type_.template capability<Capability>().bind(*this);
  }
  [[nodiscard]] GNEISS_META_API result<basic_sequence_view<Access>> as_sequence() const noexcept;
  [[nodiscard]] GNEISS_META_API result<basic_associative_view<Access>>
  as_associative() const noexcept;
  [[nodiscard]] GNEISS_META_API result<basic_optional_view<Access>> as_optional() const noexcept;
  [[nodiscard]] GNEISS_META_API result<basic_reference_view<Access>> as_reference() const noexcept;
  [[nodiscard]] GNEISS_META_API result<basic_variant_view<Access>> as_variant() const noexcept;
  /** 要求有效目标实例；类型或内容不匹配、能力缺失返回错误。 */
  [[nodiscard]] GNEISS_META_API error assign(const value&) const
    requires(mutable_access<Access>);
  template <class T>
    requires(mutable_access<Access> &&
             detail::reflected_value_kind<std::remove_cv_t<T>>() != value_kind::invalid)
  [[nodiscard]] error assign(const T& input) const {
    return assign(detail::scalar_value(input));
  }
  /** 要求有效的来源与目标实例。普通对象按值复制，引用共享控制块。 */
  [[nodiscard]] GNEISS_META_API error assign(const const_instance&) const
    requires(mutable_access<Access>);
  /** 允许移动来源对象；来源必须可直接写入。 */
  [[nodiscard]] GNEISS_META_API error move_from(const instance&) const
    requires(mutable_access<Access>);

private:
  friend class any;
  template <access_mode> friend class basic_value_ref;
  friend struct detail::instance_access;
  template <access_mode> friend class basic_instance;
  friend class cap::representation;
  friend class cap::object;
  template <access_mode> friend class basic_object_view;
  template <type_kind, template <access_mode> class> friend class cap::container;
  template <class T> friend const_instance view(const registry_ref&, const T&);
  template <class T>
    requires(!std::is_const_v<T>)
  friend instance view(const registry_ref&, T&);
  template <access_mode> friend class basic_sequence_view;
  template <access_mode> friend class basic_associative_view;
  template <access_mode> friend class basic_optional_view;
  template <access_mode> friend class basic_variant_view;
  template <access_mode> friend class basic_reference_view;
  static GNEISS_META_API basic_instance from_access(registry_ref, const type_ops&, pointer);
  [[nodiscard]] const type_ops* native_ops() const noexcept { return type_.access_; }
  basic_instance(meta::type type, pointer data) noexcept : type_(std::move(type)), data_(data) {}
  [[nodiscard]] void* mutable_data() const noexcept
    requires(mutable_access<Access>)
  {
    return const_cast<void*>(data_);
  }
  friend struct cap::capability_access;
  meta::type type_;
  const void* data_{};
};

template <access_mode Access> const_instance basic_instance<Access>::as_const() const noexcept {
  const_instance out;
  out.type_ = type_;
  out.data_ = data_;
  return out;
}

/** 借用只读左值，视图保活注册表但不保活目标对象。 */
template <class T> const_instance view(const registry_ref& registry, const T& object) {
  return const_instance::from_access(registry, detail::ops_of<std::remove_cv_t<T>>(),
                                     std::addressof(object));
}
/** 借用可写左值，沿用目标 getter/setter 与失效规则。 */
template <class T>
  requires(!std::is_const_v<T>)
instance view(const registry_ref& registry, T& object) {
  return instance::from_access(registry, detail::ops_of<T>(), std::addressof(object));
}
template <class T> void view(const registry_ref&, volatile T&) = delete;
template <class T> void view(volatile T&) = delete;
template <class T> const_instance view(const T& object) { return view(default_registry(), object); }
template <class T>
  requires(!std::is_const_v<T>)
instance view(T& object) {
  return view(default_registry(), object);
}
template <class T>
  requires(!std::is_lvalue_reference_v<T>)
void view(T&&) = delete;
template <class T>
  requires(!std::is_lvalue_reference_v<T>)
void view(const registry_ref&, T&&) = delete;
}
#include <gneiss/engine/core/meta/views/associative_view.hpp>
#include <gneiss/engine/core/meta/views/object_view.hpp>
#include <gneiss/engine/core/meta/views/optional_view.hpp>
#include <gneiss/engine/core/meta/views/reference_view.hpp>
#include <gneiss/engine/core/meta/views/sequence_view.hpp>

#include <gneiss/engine/core/meta/views/variant_view.hpp>
