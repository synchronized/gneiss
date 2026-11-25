// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/cap/reference/contract.hpp>
#include <gneiss/engine/core/meta/cap/type_capability.hpp>
#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta::cap {
class reference_facade final : public type_capability_base<reference> {
public:
  using type_capability_base::type_capability_base;
  /** 要求有效能力，返回在当前注册表解析的元素类型。 */
  [[nodiscard]] GNEISS_META_API meta::type element_type() const;
};

/** 借用引用槽位，不自动保活目标。重置/替换后须重新获取目标视图。 */
template <access_mode Access>
class basic_reference_view final : public type_capability_view_base<reference, Access> {
  using base = type_capability_view_base<reference, Access>;
  using target_type = basic_instance<Access>;
  using base::ops;

public:
  explicit basic_reference_view(const base& selected) noexcept : base(selected) {}
  /** 当前目标的运行类型；空引用仍遵循引用适配器的声明类型约定。 */
  meta::type actual_type() const {
    return ops()->dynamic_type(this->source().registry(), this->data());
  }
  /** 显式共享控制块，返回的只读强引用保活目标。 */
  ref<const void> owner() const { return ops()->owner(this->data()); }
  /** 类型擦除赋值：调用方保证 owner 地址与 source_type 匹配，必须与声明目标类型具有相同运行身份。
   */
  error assign_owner(meta::type source_type, const ref<void>& owner) const
    requires(mutable_access<Access>)
  {
    if (!source_type ||
        meta::detail::resolve_type(this->source().registry(), ops()->element()).id() !=
            source_type.id())
      return error::invalid_argument;
    ops()->set(this->data(), owner);
    return error::success;
  }

public:
  [[nodiscard]] bool has_value() const { return ops()->const_get(this->data()) != nullptr; }
  /** ref<const T> 的可写视图仍不能修改目标，可经 as_const().get() 读取。 */
  [[nodiscard]] result<target_type> get() const {
    if constexpr (is_mutable_v<Access>) {
      if (!ops()->get)
        return error::unsupported;
      auto* p = ops()->get(this->data());
      if (!p)
        return error::not_found;
      auto owned = owner();
      return instance::from_object(actual_type(), const_cast<void*>(owned.get()));
    } else {
      auto* p = ops()->const_get(this->data());
      if (!p)
        return error::not_found;
      auto owned = owner();
      return const_instance::from_object(actual_type(), owned.get());
    }
  }
  /** 共享源控制块；仅允许相同引用类型，不复制目标。 */
  [[nodiscard]] error assign(const const_reference_view& source) const
    requires(mutable_access<Access>)
  {
    return this->source().assign(source.get_instance());
  }
  /** 只清空当前引用；最后一次释放遵循原删除器。 */
  void reset() const
    requires(mutable_access<Access>)
  {
    ops()->reset(this->data());
  }
};
}
