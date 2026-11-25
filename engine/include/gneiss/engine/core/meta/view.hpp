// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/meta/instance.hpp>
#include <gneiss/engine/core/meta/ops/type_ops.hpp>
#include <gneiss/engine/core/meta/registry.hpp>

namespace gneiss::meta {
/** 借用只读左值，视图保活注册表但不保活目标对象。 */
template <class T> const_instance view(const registry_ref& registry, const T& object) {
  return const_instance::from_access(registry, detail::ops_of<std::remove_cv_t<T>>(),
                                     std::addressof(object));
}
/** 借用可写左值，沿用目标 getter/setter 与失效规则。 */
template <class T>
  requires(!std::is_const_v<T>)
instance view(const registry_ref& registry, T& object) {
  return instance::from_access(registry, detail::ops_of<T>(), std::addressof(object));
}
template <class T> void view(const registry_ref&, volatile T&) = delete;
template <class T> void view(volatile T&) = delete;
template <class T> const_instance view(const T& object) { return view(default_registry(), object); }
template <class T>
  requires(!std::is_const_v<T>)
instance view(T& object) {
  return view(default_registry(), object);
}
template <class T>
  requires(!std::is_lvalue_reference_v<T>)
void view(T&&) = delete;
template <class T>
  requires(!std::is_lvalue_reference_v<T>)
void view(const registry_ref&, T&&) = delete;
}
