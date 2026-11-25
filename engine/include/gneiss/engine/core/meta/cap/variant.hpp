// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/cap/type_capability.hpp>
#include <gneiss/engine/core/meta/cap/variant/contract.hpp>
#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta::cap {
class variant_facade final : public type_capability_base<variant> {
public:
  using type_capability_base::type_capability_base;
  [[nodiscard]] GNEISS_META_API std::size_t alternative_count() const noexcept;
  [[nodiscard]] GNEISS_META_API std::span<const std::string_view> names() const noexcept;
  /** 越界返回 invalid_argument；不要求分支已注册。 */
  [[nodiscard]] GNEISS_META_API result<meta::type> alternative(std::size_t) const;
};

/** 借用当前分支；select 后所有旧分支视图失效。未配置标签不影响内存访问。 */
template <access_mode Access>
class basic_variant_view final : public type_capability_view_base<variant, Access> {
  using base = type_capability_view_base<variant, Access>;
  using target_type = basic_instance<Access>;
  using base::ops;

public:
  explicit basic_variant_view(const base& selected) noexcept : base(selected) {}
  bool valueless() const { return ops()->valueless(this->data()); }
  result<std::size_t> index() const {
    if (valueless())
      return error::invalid_state;
    return ops()->index(this->data());
  }
  result<target_type> value() const {
    auto i = index();
    if (!i)
      return i.error();
    if constexpr (is_mutable_v<Access>)
      return instance::from_access(this->source().registry(), ops()->alternatives[*i](),
                                   ops()->get(this->data()));
    else
      return const_instance::from_access(this->source().registry(), ops()->alternatives[*i](),
                                         ops()->const_get(this->data()));
  }
  error select(std::size_t i) const
    requires(mutable_access<Access>)
  {
    return ops()->select(this->data(), i);
  }
};
}
