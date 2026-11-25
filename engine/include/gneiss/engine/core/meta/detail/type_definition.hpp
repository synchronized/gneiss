// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/engine/core/meta/export.hpp>
#include <gneiss/engine/core/meta/capabilities/binding.hpp>

#include <gneiss/engine/core/meta/property.hpp>
#include <gneiss/engine/core/meta/registry_fwd.hpp>
#include <gneiss/engine/core/base/type_id.hpp>
#include <gneiss/engine/core/base/result.hpp>

#include <functional>
#include <span>

namespace gneiss::meta {
namespace cap {
struct capability_access;
class representation_facade;
class variant;
class enumeration;
class object;
template <type_kind, template <access_mode> class> class container;
}
namespace detail {
struct instance_access;
template <class T> class type_builder;
struct type_factory;
struct type_record;
}
/** 只读类型视图；持有注册表，不持有对象。借出的元数据不得超过本视图寿命。 */
class type {
public:
  type() = default;
  type(const type&) = default;
  type& operator=(const type&) = default;
  /** 借用冻结扩展元数据；缺少此类扩展返回 nullptr。 */
  template <class T> [[nodiscard]] const T* extension() const noexcept {
    return static_cast<const T*>(extension(runtime_type_of<T>()));
  }
  [[nodiscard]] GNEISS_META_API const void* extension(gneiss::type_id) const noexcept;
  [[nodiscard]] explicit operator bool() const noexcept { return access_ || record_; }
  /** 是否关联冻结注册数据；原生类型有效并不要求已注册。 */
  [[nodiscard]] bool registered() const noexcept { return record_ != nullptr; }
  [[nodiscard]] GNEISS_META_API type_kind kind() const noexcept;
  [[nodiscard]] GNEISS_META_API bool is_enum() const noexcept;
  [[nodiscard]] GNEISS_META_API gneiss::type_id id() const noexcept;
  [[nodiscard]] GNEISS_META_API gneiss::guid guid() const noexcept;
  [[nodiscard]] GNEISS_META_API value_kind scalar_kind() const noexcept;
  /** 注册对象名称；没有注册名称时返回空字符串，借用期间须保活句柄。 */
  [[nodiscard]] GNEISS_META_API std::string_view name() const noexcept;
  /** 未登记版本的类型返回零。 */
  [[nodiscard]] GNEISS_META_API std::uint32_t schema_version() const noexcept;
  [[nodiscard]] const registry_ref& registry() const noexcept { return registry_; }
  /** 查询静态能力；不支持时返回空 capability，不要求已有对象或已注册字段。 */
  template <class Capability> [[nodiscard]] auto capability() const {
    using C = std::remove_cvref_t<Capability>;
    return typename C::facade_type{*this};
  }

  /** 同注册表内按类型身份比较；跨表比较身份时显式使用 id/guid。 */
  friend GNEISS_META_API bool operator==(const type&, const type&) noexcept;

private:
  template <cap::contract C> struct capability_extension {
    cap::binding<C> binding;
  };
  template <class T> friend class detail::type_builder;
  friend struct cap::capability_access;
  [[nodiscard]] GNEISS_META_API const void* native_capability(gneiss::type_id) const noexcept;
  template <access_mode> friend class basic_instance;
  template <access_mode> friend class basic_value_ref;
  friend class any;
  friend struct detail::instance_access;
  friend struct detail::type_factory;
  friend class cap::variant;
  friend class cap::enumeration;
  friend class cap::object;
  template <type_kind, template <access_mode> class> friend class cap::container;
  registry_ref registry_;
  const type_ops* access_{};
  const detail::type_record* record_{};
};
namespace cap {
/** 返回由类型句柄保活的绑定，调用者须保留该句柄。 */
struct capability_access {
  template <access_mode Access>
  [[nodiscard]] static auto data(const basic_instance<Access>& source) noexcept {
    if constexpr (is_mutable_v<Access>)
      return source.mutable_data();
    else
      return source.data_;
  }

  [[nodiscard]] static GNEISS_META_API const binding<sequence>*
  native_sequence(const meta::type&) noexcept;
  [[nodiscard]] static GNEISS_META_API const binding<representation>*
  native_representation(const meta::type&) noexcept;
  template <contract C>
  [[nodiscard]] static const binding<C>* find(const meta::type& type) noexcept {
    if constexpr (std::is_same_v<C, sequence>)
      return native_sequence(type);
    else if constexpr (std::is_same_v<C, representation>)
      return native_representation(type);
    else {
      if (const auto* native = type.native_capability(runtime_type_of<C>()))
        return static_cast<const binding<C>*>(native);
      const auto* extension = type.extension<meta::type::capability_extension<C>>();
      return extension ? &extension->binding : nullptr;
    }
  }
};
}
namespace detail {
GNEISS_META_API meta::type resolve_type(const registry_ref&, const type_ops&);
}
} // namespace gneiss::meta
