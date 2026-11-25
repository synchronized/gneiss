// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta {
/** 借用视图；不延长目标寿命，结构修改后需重新获取元素视图。 */
template <access_mode Access> class basic_associative_view {
  template <access_mode> friend class basic_associative_view;
  using target_type = basic_instance<Access>;
  template <access_mode> friend class basic_instance;
  template <type_kind, template <access_mode> class> friend class cap::container;
  explicit basic_associative_view(target_type target) : target_(std::move(target)) {}
  const_instance readonly() const noexcept {
    if constexpr (is_mutable_v<Access>)
      return target_.as_const();
    else
      return target_;
  }
  const associative_ops* ops() const noexcept {
    return readonly().native_ops()->template get<associative_ops>();
  }
  target_type target_;

public:
  static_assert(is_const_v<Access> || is_mutable_v<Access>);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  /** 借用同一目标并移除写入能力，不复制目标数据。 */
  [[nodiscard]] basic_associative_view<access_mode::read_only> as_const() const noexcept {
    return basic_associative_view<access_mode::read_only>{target_.as_const()};
  }
  [[nodiscard]] std::size_t size() const {
    auto v = readonly();
    return ops()->size(v.data_);
  }
  [[nodiscard]] result<std::vector<std::string>> keys() const {
    auto v = readonly();
    auto keys = ops()->keys(v.data_);
    for (const auto& key : keys)
      if (!valid_scalar(value{key}))
        return error::invalid_argument;
    return keys;
  }
  [[nodiscard]] result<target_type> find(std::string_view key) const {
    auto v = readonly();
    if constexpr (is_mutable_v<Access>) {
      if (!ops()->find)
        return error::unsupported;
      auto* p = ops()->find(target_.mutable_data(), key);
      if (!p)
        return error::not_found;
      return instance::from_access(v.registry(), ops()->element(), p);
    } else {
      auto* p = ops()->const_find(v.data_, key);
      if (!p)
        return error::not_found;
      return const_instance::from_access(v.registry(), ops()->element(), p);
    }
  }
  [[nodiscard]] result<target_type> insert(std::string_view key) const
    requires(mutable_access<Access>)
  {
    if (!valid_scalar(value{std::string(key)}))
      return error::invalid_argument;
    auto v = readonly();
    if (!ops()->insert)
      return error::unsupported;
    return instance::from_access(v.registry(), ops()->element(),
                                 ops()->insert(target_.mutable_data(), key));
  }
  [[nodiscard]] error erase(std::string_view key) const
    requires(mutable_access<Access>)
  {
    if (!ops()->erase)
      return error::unsupported;
    return ops()->erase(target_.mutable_data(), key) ? error::success : error::not_found;
  }
  [[nodiscard]] error clear() const
    requires(mutable_access<Access>)
  {
    if (!ops()->clear)
      return error::unsupported;
    ops()->clear(target_.mutable_data());
    return error::success;
  }
};
}
