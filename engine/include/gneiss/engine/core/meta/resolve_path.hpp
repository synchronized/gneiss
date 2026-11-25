// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/cap/associative.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/cap/sequence.hpp>
#include <gneiss/engine/core/meta/instance.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>

#include <gneiss/engine/core/data/property_path.hpp>

namespace gneiss::meta {
/** 按路径读取 value；计算属性的临时存储在内部管理，不向外返回临时借用。 */
[[nodiscard]] GNEISS_META_API result<value>
read_path(const const_instance&, std::span<const property_step>, bool persistent = false);
/** 设置路径叶值。受约束属性复用拥有值或复制借用值，内层成功后经 setter 写回。
 * 复制遵循 C++ 语义，不保证 ref 指向对象的深拷贝或跨属性事务。 */
[[nodiscard]] GNEISS_META_API error write_path(const instance&, std::span<const property_step>,
                                               const value&, bool persistent = false);

/** 每次从根重新定位；持久化地址拒绝可变序列的位置下标。 */
namespace detail {
template <access_mode Access>
result<basic_value_ref<Access>> resolve_step(const basic_instance<Access>& root,
                                             const property_step& step, bool persistent) {
  using location = basic_value_ref<Access>;
  if (const auto* property = std::get_if<property_id>(&step)) {
    auto object = root.template capability<cap::object>();
    if (!object)
      return object.error();
    return object->member(*property);
  }
  if (const auto* key = std::get_if<std::string>(&step)) {
    auto map = root.as_associative();
    if (!map)
      return map.error();
    auto next = map->find(*key);
    return next ? result<location>{location::from_instance(std::move(*next))}
                : result<location>{next.error()};
  }
  auto sequence = root.as_sequence();
  if (!sequence)
    return sequence.error();
  const auto* id = std::get_if<guid>(&step);
  if (!id && persistent && !root.type().template capability<cap::sequence>().is_fixed_size())
    return error::unsupported;
  if (!id)
    return sequence->element(std::get<std::size_t>(step));
  auto next = sequence->find(*id);
  return next ? result<location>{location::from_instance(std::move(*next))}
              : result<location>{next.error()};
}
}
template <access_mode Access>
result<basic_value_ref<Access>> resolve_path(basic_instance<Access> root,
                                             std::span<const property_step> path,
                                             bool persistent = false) {
  auto current = basic_value_ref<Access>::from_instance(std::move(root));
  for (const auto& step : path) {
    auto object = current.try_borrow();
    if (!object.type())
      return current ? error::unsupported : error::invalid_state;
    auto next = detail::resolve_step(object, step, persistent);
    if (!next)
      return next.error();
    current = std::move(*next);
  }
  return current;
}
}
