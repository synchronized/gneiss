// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/cap/type_capability.hpp>
#include <gneiss/engine/core/meta/instance.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>

namespace gneiss::asset::cap {
class reference_facade;
template <meta::access_mode Access> class basic_reference_view;

/** 持久化资产引用。访问 GUID 不发起加载，也不改变资产的驻留状态。 */
struct reference {
  struct ops_type {
    meta::type (*target_type)(const meta::registry_ref&){};
    guid (*get)(const void*){};
    void (*set)(void*, guid){};
    [[nodiscard]] constexpr bool valid() const noexcept { return target_type && get; }
  };
  using facade_type = reference_facade;
  template <meta::access_mode Access> using view_type = basic_reference_view<Access>;
};

class reference_facade final : public meta::cap::type_capability_base<reference> {
public:
  using type_capability_base::type_capability_base;
  /** 在引用字段所属注册表内解析声明的资产类型；能力无效时返回空类型。 */
  [[nodiscard]] meta::type target_type() const {
    return ops() ? ops()->target_type(registry()) : meta::type{};
  }
};

template <meta::access_mode Access>
class basic_reference_view final : public meta::cap::type_capability_view_base<reference, Access> {
  using base = meta::cap::type_capability_view_base<reference, Access>;

public:
  explicit basic_reference_view(const base& selected) : base(selected) {}
  [[nodiscard]] result<guid> get() const {
    if (!this->ops())
      return error::invalid_state;
    return this->ops()->get(this->data());
  }
  /** nil 清空引用。字段的 setter 由逻辑位置负责提交。 */
  [[nodiscard]] result<void> set(guid id) const
    requires meta::mutable_access<Access>
  {
    if (!this->ops())
      return error::invalid_state;
    if (!this->ops()->set)
      return error::unsupported;
    this->ops()->set(this->data(), id);
    return {};
  }
};

/** 通过逻辑位置写入身份。按值 getter 的候选值经属性 setter 提交。 */
inline result<void> set_reference_id(const meta::value_ref& location, guid id) {
  return location.modify([id](const meta::instance& field) -> result<void> {
    auto view = field.capability<reference>();
    if (!view)
      return view.error();
    return view->set(id);
  });
}
}
