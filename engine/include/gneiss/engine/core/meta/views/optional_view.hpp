// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::meta {
/** 借用视图；不延长目标寿命，结构修改后需重新获取元素视图。 */
template <access_mode Access> class basic_optional_view {
  template <access_mode> friend class basic_optional_view;
  using target_type = basic_instance<Access>;
  template <access_mode> friend class basic_instance;
  template <type_kind, template <access_mode> class> friend class cap::container;
  explicit basic_optional_view(target_type target) : target_(std::move(target)) {}
  const_instance readonly() const noexcept {
    if constexpr (is_mutable_v<Access>)
      return target_.as_const();
    else
      return target_;
  }
  const optional_ops* ops() const noexcept {
    return readonly().native_ops()->template get<optional_ops>();
  }
  target_type target_;

public:
  static_assert(is_const_v<Access> || is_mutable_v<Access>);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  /** 借用同一目标并移除写入能力，不复制目标数据。 */
  [[nodiscard]] basic_optional_view<access_mode::read_only> as_const() const noexcept {
    return basic_optional_view<access_mode::read_only>{target_.as_const()};
  }
  [[nodiscard]] bool has_value() const { return ops()->has_value(readonly().data_); }
  [[nodiscard]] result<target_type> get() const {
    auto v = readonly();
    if (!ops()->has_value(v.data_))
      return error::not_found;
    if constexpr (is_mutable_v<Access>) {
      if (!ops()->get)
        return error::unsupported;
      return instance::from_access(v.registry(), ops()->element(),
                                   ops()->get(target_.mutable_data()));
    } else {
      return const_instance::from_access(v.registry(), ops()->element(), ops()->const_get(v.data_));
    }
  }
  [[nodiscard]] error reset() const
    requires(mutable_access<Access>)
  {
    if (!ops()->reset)
      return error::unsupported;
    ops()->reset(target_.mutable_data());
    return error::success;
  }
  [[nodiscard]] result<target_type> ensure() const
    requires(mutable_access<Access>)
  {
    if (!ops()->has_value(readonly().data_)) {
      if (!ops()->ensure)
        return error::unsupported;
      ops()->ensure(target_.mutable_data());
    }
    return get();
  }
};
}
