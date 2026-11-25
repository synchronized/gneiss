// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/cap/associative/contract.hpp>
#include <gneiss/engine/core/meta/cap/type_capability.hpp>
#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta::cap {
class associative_facade final : public type_capability_base<associative> {
public:
  using type_capability_base::type_capability_base;
  /** 要求有效能力，返回在当前注册表解析的元素类型。 */
  [[nodiscard]] GNEISS_META_API meta::type element_type() const;
};

/** 借用视图；不延长目标寿命，结构修改后需重新获取元素视图。 */
template <access_mode Access>
class basic_associative_view final : public type_capability_view_base<associative, Access> {
  using base = type_capability_view_base<associative, Access>;
  using target_type = basic_instance<Access>;
  using base::ops;

public:
  explicit basic_associative_view(const base& selected) noexcept : base(selected) {}
  [[nodiscard]] std::size_t size() const { return ops()->size(this->data()); }
  [[nodiscard]] result<std::vector<std::string>> keys() const {
    auto keys = ops()->keys(this->data());
    for (const auto& key : keys)
      if (!valid_scalar(value{key}))
        return error::invalid_argument;
    return keys;
  }
  [[nodiscard]] result<target_type> find(std::string_view key) const {
    if constexpr (is_mutable_v<Access>) {
      if (!ops()->find)
        return error::unsupported;
      auto* p = ops()->find(this->data(), key);
      if (!p)
        return error::not_found;
      return instance::from_access(this->source().registry(), ops()->element(), p);
    } else {
      auto* p = ops()->const_find(this->data(), key);
      if (!p)
        return error::not_found;
      return const_instance::from_access(this->source().registry(), ops()->element(), p);
    }
  }
  [[nodiscard]] result<target_type> insert(std::string_view key) const
    requires(mutable_access<Access>)
  {
    if (!valid_scalar(value{std::string(key)}))
      return error::invalid_argument;
    if (!ops()->insert)
      return error::unsupported;
    return instance::from_access(this->source().registry(), ops()->element(),
                                 ops()->insert(this->data(), key));
  }
  [[nodiscard]] error erase(std::string_view key) const
    requires(mutable_access<Access>)
  {
    if (!ops()->erase)
      return error::unsupported;
    return ops()->erase(this->data(), key) ? error::success : error::not_found;
  }
  [[nodiscard]] error clear() const
    requires(mutable_access<Access>)
  {
    if (!ops()->clear)
      return error::unsupported;
    ops()->clear(this->data());
    return error::success;
  }
};
}
