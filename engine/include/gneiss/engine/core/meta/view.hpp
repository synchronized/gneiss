// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/meta/instance.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>

namespace gneiss::meta {
/** 借用业务对象左值。注册表由视图保活，对象由调用方保活。 */
template <detail::view_object T>
const_instance view(const registry_ref& registry, const T& object) {
  return const_instance::from_access(registry, detail::ops_of<std::remove_cv_t<T>>(),
                                     std::addressof(object));
}
template <detail::view_object T>
  requires(!std::is_const_v<T>)
instance view(const registry_ref& registry, T& object) {
  return instance::from_access(registry, detail::ops_of<std::remove_cv_t<T>>(),
                               std::addressof(object));
}
template <detail::view_object T> void view(const registry_ref&, const T&&) = delete;

/** 以相同地址及访问权限重新借用；空实例返回 invalid_state，动态描述跨表返回 invalid_argument。 */
template <access_mode A>
[[nodiscard]] result<basic_instance<A>> view(const registry_ref& registry,
                                             basic_instance<A> source) {
  if (!source)
    return error::invalid_state;
  auto target = resolve(registry, source.type_);
  if (!target)
    return error::invalid_argument;
  return basic_instance<A>{std::move(target), source.data()};
}

template <detail::view_object T> const_instance view(const T& object) {
  return view(default_registry(), object);
}
template <detail::view_object T>
  requires(!std::is_const_v<T>)
instance view(T& object) {
  return view(default_registry(), object);
}
template <detail::view_object T> void view(const T&&) = delete;
}
