// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/cap/optional/contract.hpp>
#include <gneiss/engine/core/meta/cap/type_capability.hpp>
#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta::cap {
class optional_facade final : public type_capability_base<optional> {
public:
  using type_capability_base::type_capability_base;
  /** 要求有效能力，返回在当前注册表解析的元素类型。 */
  [[nodiscard]] GNEISS_META_API meta::type element_type() const;
};

/** 借用视图；不延长目标寿命，结构修改后需重新获取元素视图。 */
template <access_mode Access>
class basic_optional_view final : public type_capability_view_base<optional, Access> {
  using base = type_capability_view_base<optional, Access>;
  using target_type = basic_instance<Access>;
  using base::ops;

public:
  explicit basic_optional_view(const base& selected) noexcept : base(selected) {}
  [[nodiscard]] bool has_value() const { return ops()->has_value(this->data()); }
  [[nodiscard]] result<target_type> get() const {
    if (!ops()->has_value(this->data()))
      return error::not_found;
    if constexpr (is_mutable_v<Access>) {
      if (!ops()->get)
        return error::unsupported;
      return instance::from_access(this->source().registry(), ops()->element(),
                                   ops()->get(this->data()));
    } else {
      return const_instance::from_access(this->source().registry(), ops()->element(),
                                         ops()->const_get(this->data()));
    }
  }
  [[nodiscard]] error reset() const
    requires(mutable_access<Access>)
  {
    if (!ops()->reset)
      return error::unsupported;
    ops()->reset(this->data());
    return error::success;
  }
  [[nodiscard]] result<target_type> ensure() const
    requires(mutable_access<Access>)
  {
    if (!ops()->has_value(this->data())) {
      if (!ops()->ensure)
        return error::unsupported;
      ops()->ensure(this->data());
    }
    return get();
  }
};
}
