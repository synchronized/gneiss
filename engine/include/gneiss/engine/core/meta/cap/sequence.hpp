// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/cap/sequence/contract.hpp>
#include <gneiss/engine/core/meta/cap/type_capability.hpp>
#include <gneiss/engine/core/meta/instance.hpp>
#include <unordered_set>

namespace gneiss::meta::cap {
/** 不依赖容器实例的类型能力；保活类型上下文，不复制能力数据。 */
class sequence_facade final : public type_capability_base<sequence> {
public:
  using type_capability_base::type_capability_base;
  [[nodiscard]] GNEISS_META_API meta::type element_type() const;
  /** 下列查询要求有效能力视图。 */
  [[nodiscard]] GNEISS_META_API bool is_fixed_size() const noexcept;
  [[nodiscard]] GNEISS_META_API bool has_identity() const noexcept;
  [[nodiscard]] GNEISS_META_API bool is_resizable() const noexcept;
  [[nodiscard]] GNEISS_META_API bool supports_replacement() const noexcept;
};

/** 借用容器并持有已选的序列绑定，结构修改后按索引重新获取元素。 */
template <access_mode Access>
class basic_sequence_view final : public type_capability_view_base<sequence, Access> {
  using base = type_capability_view_base<sequence, Access>;
  using target_type = basic_instance<Access>;
  using base::ops;

public:
  explicit basic_sequence_view(const base& selected) noexcept : base(selected) {}
  [[nodiscard]] const_sequence_view as_const() const noexcept { return base::as_const(); }
  [[nodiscard]] std::size_t size() const { return ops()->size(this->data()); }
  /** 取得当前索引的位置。每次访问重新检查范围，容器须由调用方保活。 */
  [[nodiscard]] GNEISS_META_API result<basic_value_ref<Access>> element(std::size_t index) const;
  [[nodiscard]] result<target_type> at(std::size_t index) const {
    auto count = size();
    if (index >= count)
      return error::not_found;
    if constexpr (is_mutable_v<Access>) {
      if (!ops()->at)
        return error::unsupported;
      return instance::from_access(this->source().registry(), ops()->element(),
                                   ops()->at(this->data(), index));
    } else {
      if (!ops()->const_at)
        return error::unsupported;
      return const_instance::from_access(this->source().registry(), ops()->element(),
                                         ops()->const_at(this->data(), index));
    }
  }
  [[nodiscard]] result<guid> identity(std::size_t index) const {
    if (!ops()->identity)
      return error::unsupported;
    auto count = size();
    if (index >= count)
      return error::not_found;
    auto id = ops()->identity(this->data(), index);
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
    return ops()->replace(this->data(), [&](void* data, const type_ops& native) {
      auto candidate = instance::from_access(this->source().registry(), native, data);
      return initialize(candidate);
    });
  }
  [[nodiscard]] error resize(std::size_t count) const
    requires(mutable_access<Access>)
  {
    if (!ops()->resize)
      return count == ops()->size(this->data())
                 ? error::success
                 : (ops()->fixed_size ? error::invalid_argument : error::unsupported);
    if (ops()->max_size && count > ops()->max_size(this->data()))
      return error::invalid_argument;
    ops()->resize(this->data(), count);
    return error::success;
  }
};
}
