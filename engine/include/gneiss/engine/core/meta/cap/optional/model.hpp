// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/cap/optional/contract.hpp>
#include <memory>
#include <optional>
#include <type_traits>

namespace gneiss::meta::cap {
template <class T> struct optional_traits {
  static constexpr bool enabled = false;
};
template <class E> struct optional_traits<std::optional<E>> {
  using value_type = std::optional<E>;
  static constexpr bool enabled = true;
  using element = E;
};
template <class Traits> struct capability_model<optional, Traits> {
  using T = typename Traits::value_type;
  using E = typename Traits::element;
  static constexpr optional_ops make_ops() {
    optional_ops table{&meta::detail::ops_of<E>,
                       [](const void* p) { return static_cast<const T*>(p)->has_value(); },
                       [](const void* p) -> const void* {
                         const auto& v = *static_cast<const T*>(p);
                         return v ? std::addressof(*v) : nullptr;
                       },
                       [](void* p) -> void* {
                         auto& v = *static_cast<T*>(p);
                         return v ? std::addressof(*v) : nullptr;
                       },
                       [](void* p) { static_cast<T*>(p)->reset(); }};
    if constexpr (std::is_default_constructible_v<E>)
      table.ensure = [](void* p) {
        auto& v = *static_cast<T*>(p);
        if (!v)
          v.emplace();
      };
    return table;
  }
  inline static constexpr auto ops = make_ops();
};
}
