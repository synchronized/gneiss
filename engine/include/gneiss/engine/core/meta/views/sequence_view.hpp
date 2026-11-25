// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/instance.hpp>

#include <unordered_set>

namespace gneiss::meta {
/** 借用视图；不延长目标寿命，结构修改后需重新获取元素视图。 */
template <access_mode Access> class basic_sequence_view {
  template <access_mode> friend class basic_sequence_view;
  using target_type = basic_instance<Access>;
  template <access_mode> friend class basic_instance;
  template <type_kind, template <access_mode> class> friend class cap::container;
  explicit basic_sequence_view(target_type target) : target_(std::move(target)) {}
  const_instance readonly() const noexcept {
    if constexpr (is_mutable_v<Access>)
      return target_.as_const();
    else
      return target_;
  }
  const sequence_ops* ops() const noexcept {
    return readonly().native_ops()->template get<sequence_ops>();
  }
  target_type target_;

public:
  static_assert(is_const_v<Access> || is_mutable_v<Access>);
  static constexpr access_mode access = Access;
  static constexpr bool is_mutable = is_mutable_v<Access>;
  /** 借用同一目标并移除写入能力，不复制目标数据。 */
  [[nodiscard]] basic_sequence_view<access_mode::read_only> as_const() const noexcept {
    return basic_sequence_view<access_mode::read_only>{target_.as_const()};
  }
  [[nodiscard]] std::size_t size() const {
    auto v = readonly();
    return ops()->size(v.data_);
  }
  /** 取得当前索引的位置。每次访问重新检查范围，容器须由调用方保活。 */
  [[nodiscard]] GNEISS_META_API result<basic_value_ref<Access>> element(std::size_t index) const;
  [[nodiscard]] result<target_type> at(std::size_t index) const {
    auto v = readonly();
    auto count = size();
    if (index >= count)
      return error::not_found;
    if constexpr (is_mutable_v<Access>) {
      if (!ops()->at)
        return error::unsupported;
      return instance::from_access(v.registry(), ops()->element(),
                                   ops()->at(target_.mutable_data(), index));
    } else {
      if (!ops()->const_at)
        return error::unsupported;
      return const_instance::from_access(v.registry(), ops()->element(),
                                         ops()->const_at(v.data_, index));
    }
  }
  [[nodiscard]] result<guid> identity(std::size_t index) const {
    if (!ops()->identity)
      return error::unsupported;
    auto count = size();
    if (index >= count)
      return error::not_found;
    auto id = ops()->identity(readonly().data_, index);
    return id ? result<guid>{id} : result<guid>{error::invalid_argument};
  }
  /** 拒绝空身份或重号；查找失败不回退下标。 */
  [[nodiscard]] result<target_type> find(guid id) const {
    if (!id)
      return error::invalid_argument;
    if (!ops()->identity)
      return error::unsupported;
    auto count = size();
    std::unordered_set<guid, guid_hash> seen;
    std::size_t found = count;
    for (std::size_t i = 0; i < count; ++i) {
      auto current = identity(i);
      if (!current)
        return current.error();
      if (!seen.insert(*current).second)
        return error::invalid_argument;
      if (*current == id)
        found = i;
    }
    return found == count ? result<target_type>{error::not_found} : at(found);
  }
  /** 在临时序列上初始化，再通过容器约束校验并替换；不开放原集合可写元素。 */
  [[nodiscard]] error replace(const std::function<error(const instance&)>& initialize) const
    requires(mutable_access<Access>)
  {
    if (!ops()->replace)
      return error::unsupported;
    if (!initialize)
      return error::invalid_argument;
    return ops()->replace(target_.mutable_data(), [&](void* data, const type_ops& native) {
      auto candidate = instance::from_access(readonly().registry(), native, data);
      return initialize(candidate);
    });
  }
  [[nodiscard]] error resize(std::size_t count) const
    requires(mutable_access<Access>)
  {
    auto v = readonly();
    if (!ops()->resize)
      return count == ops()->size(v.data_)
                 ? error::success
                 : (ops()->fixed_size ? error::invalid_argument : error::unsupported);
    if (ops()->max_size && count > ops()->max_size(v.data_))
      return error::invalid_argument;
    ops()->resize(target_.mutable_data(), count);
    return error::success;
  }
};
}
