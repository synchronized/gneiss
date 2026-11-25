// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/meta/cap/type_capability.hpp>
#include <gneiss/engine/core/meta/export.hpp>
#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta::cap {
class object_facade;
template <access_mode Access> class basic_object_view;
struct object_metadata_ops;

struct object {
  using ops_type = object_metadata_ops;
  using facade_type = object_facade;
  template <access_mode Access> using view_type = basic_object_view<Access>;
};
template <> inline constexpr bool has_native_slot<object> = true;
using const_object_view = basic_object_view<access_mode::read_only>;
using object_view = basic_object_view<access_mode::read_write>;

/** 固定元数据协议，字段和构造信息由传入类型的注册表保活。 */
struct object_metadata_ops {
  [[nodiscard]] static GNEISS_META_API property_range properties(const meta::type&) noexcept;
  [[nodiscard]] static GNEISS_META_API property find_property(const meta::type&,
                                                              property_id id) noexcept;
  [[nodiscard]] static GNEISS_META_API property find_property(const meta::type&,
                                                              std::string_view name) noexcept;
  [[nodiscard]] static GNEISS_META_API meta::type base_type(const meta::type&);
  [[nodiscard]] static GNEISS_META_API bool can_construct(const meta::type&) noexcept;
  [[nodiscard]] static GNEISS_META_API result<ref<void>> construct(const meta::type&);
  [[nodiscard]] static GNEISS_META_API result<const void*>
  cast_address(const meta::type&, meta::type target, const void* address);
};

class object_facade final : public type_capability_base<object> {
public:
  using type_capability_base::type_capability_base;
  [[nodiscard]] property_range properties() const noexcept {
    return object_metadata_ops::properties(type());
  }
  [[nodiscard]] property find_property(property_id id) const noexcept {
    return object_metadata_ops::find_property(type(), id);
  }
  [[nodiscard]] property find_property(std::string_view name) const noexcept {
    return object_metadata_ops::find_property(type(), name);
  }
  [[nodiscard]] meta::type base_type() const { return object_metadata_ops::base_type(type()); }
  [[nodiscard]] bool can_construct() const noexcept {
    return object_metadata_ops::can_construct(type());
  }
  [[nodiscard]] result<ref<void>> construct() const {
    return object_metadata_ops::construct(type());
  }
  [[nodiscard]] bool is_a(meta::type target) const {
    return bool(object_metadata_ops::cast_address(type(), target, nullptr));
  }
};

/** 对象字段借用；不保活宿主，字段借用遵循宿主及容器失效规则。 */
template <access_mode Access>
class basic_object_view final : public type_capability_view_base<object, Access> {
  using base = type_capability_view_base<object, Access>;
  friend class meta::property;
  [[nodiscard]] GNEISS_META_API result<basic_value_ref<Access>> bind_field(const property&) const;

public:
  explicit basic_object_view(const base& selected) noexcept : base(selected) {}
  /** 返回调整基类地址后的借用，保留原实例的只读性；不保活宿主。 */
  [[nodiscard]] GNEISS_META_API result<basic_instance<Access>> cast(meta::type) const;
  [[nodiscard]] GNEISS_META_API property_range properties() const noexcept;
  [[nodiscard]] GNEISS_META_API result<basic_value_ref<Access>> member(property_id) const;
  [[nodiscard]] GNEISS_META_API result<basic_value_ref<Access>> member(std::string_view) const;
};
}
