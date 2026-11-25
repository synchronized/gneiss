// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <concepts>
#include <gneiss/engine/core/meta/cap/reference/contract.hpp>
#include <gneiss/engine/core/meta/object.hpp>
#include <type_traits>
#include <utility>

namespace gneiss::meta::cap {
template <class T> struct reference_traits {
  static constexpr bool enabled = false;
};
template <class E> struct reference_traits<ref<E>> {
  using value_type = ref<E>;
  static constexpr bool enabled = true;
  using element = E;
};
template <class Traits> struct capability_model<reference, Traits> {
  using T = typename Traits::value_type;
  using E = typename Traits::element;
  static_assert(!std::is_void_v<E>, "Reflected references require a concrete target type");
  static constexpr reference_ops make_ops() {
    reference_ops table{
        &meta::detail::ops_of<std::remove_const_t<E>>,
        [](const void* p) -> const void* { return static_cast<const T*>(p)->get(); }};
    if constexpr (!std::is_const_v<E>)
      table.get = [](void* p) -> void* { return static_cast<T*>(p)->get(); };
    table.owner = [](const void* p) -> ref<const void> {
      const auto& v = *static_cast<const T*>(p);
      if constexpr (std::derived_from<std::remove_const_t<E>, meta::object>)
        return v ? v.template alias<const void>(v->dynamic_address()) : ref<const void>{};
      else
        return v;
    };
    table.dynamic_type = [](const registry_ref& registry, const void* p) -> meta::type {
      const auto& v = *static_cast<const T*>(p);
      if constexpr (std::derived_from<std::remove_const_t<E>, meta::object>)
        return v ? v->dynamic_type(registry)
                 : meta::detail::resolve_type(registry,
                                              meta::detail::ops_of<std::remove_const_t<E>>());
      else
        return meta::detail::resolve_type(registry, meta::detail::ops_of<std::remove_const_t<E>>());
    };
    table.set = [](void* p, const ref<void>& v) {
      *static_cast<T*>(p) = v.template alias<E>(static_cast<E*>(v.get()));
    };
    table.reset = [](void* p) { static_cast<T*>(p)->reset(); };
    if constexpr (!std::is_const_v<E> && std::derived_from<E, meta::object>) {
      table.read_object = [](const void* p) -> ref<meta::object> {
        return *static_cast<const T*>(p);
      };
      table.write_object = [](void* p, const ref<meta::object>& source) -> error {
        if (!source) {
          static_cast<T*>(p)->reset();
          return error::success;
        }
        auto* target = dynamic_cast<E*>(source.get());
        if (!target)
          return error::invalid_argument;
        *static_cast<T*>(p) = source.alias(target);
        return error::success;
      };
    }
    return table;
  }
  inline static constexpr auto ops = make_ops();
};
}
