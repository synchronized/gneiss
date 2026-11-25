// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <array>
#include <gneiss/engine/core/data/value.hpp>
#include <gneiss/engine/core/data/value_edit.hpp>
#include <gneiss/engine/core/meta/cap/variant/contract.hpp>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>

namespace gneiss::meta::cap {
/** 稳定分支名显式配置；供视图查询和持久化使用，未配置时仍支持按索引访问。 */
template <class T> struct variant_case_traits {};
template <> struct variant_case_traits<property_step> {
  static constexpr std::array<std::string_view, 4> names{"property", "index", "key", "element"};
};

template <> struct variant_case_traits<value_operation> {
  static constexpr std::array<std::string_view, 6> names{"set",  "insert",    "erase",
                                                         "move", "put_entry", "erase_entry"};
};

template <class T> struct variant_traits {
  static constexpr bool enabled = false;
};
template <class... T> struct variant_traits<std::variant<T...>> {
  static constexpr bool enabled = true;
  using value_type = std::variant<T...>;
  using storage_type = value_type;
  static auto& storage(storage_type& v) noexcept { return v; }
  static const auto& storage(const storage_type& v) noexcept { return v; }
};
template <> struct variant_traits<gneiss::value> {
  static constexpr bool enabled = true;
  using value_type = gneiss::value;
  using storage_type = gneiss::value::storage_type;
  static auto& storage(gneiss::value& v) noexcept { return v.payload; }
  static const auto& storage(const gneiss::value& v) noexcept { return v.payload; }
};
template <> struct variant_case_traits<gneiss::value> {
  static constexpr std::array<std::string_view, 22> names{"invalid",
                                                          "bool",
                                                          "int64",
                                                          "uint64",
                                                          "float32",
                                                          "float64",
                                                          "string",
                                                          "guid",
                                                          "vec2",
                                                          "vec3",
                                                          "vec4",
                                                          "quaternion",
                                                          "matrix3",
                                                          "matrix4",
                                                          "object",
                                                          "record",
                                                          "sequence",
                                                          "map",
                                                          "optional",
                                                          "variant",
                                                          "asset_reference",
                                                          "object_reference"};
};
template <class T, std::size_t I = 0> error select_variant(T& value, std::size_t index) {
  if constexpr (I == std::variant_size_v<T>)
    return error::invalid_argument;
  else {
    if (index == I) {
      if constexpr (std::is_default_constructible_v<std::variant_alternative_t<I, T>>) {
        value.template emplace<I>();
        return error::success;
      } else
        return error::unsupported;
    }
    return select_variant<T, I + 1>(value, index);
  }
}
template <class Traits> struct capability_model<variant, Traits> {
  using T = typename Traits::value_type;
  using S = typename Traits::storage_type;
  inline static constexpr auto alternatives = []<std::size_t... I>(std::index_sequence<I...>) {
    return std::array<variant_ops::alternative_type, sizeof...(I)>{
        &meta::detail::ops_of<std::variant_alternative_t<I, S>>...};
  }(std::make_index_sequence<std::variant_size_v<S>>{});
  static constexpr variant_ops make_ops() {
    variant_ops table{
        alternatives,
        {},
        [](const void* p) {
          return Traits::storage(*static_cast<const T*>(p)).valueless_by_exception();
        },
        [](const void* p) { return Traits::storage(*static_cast<const T*>(p)).index(); },
        [](const void* p) -> const void* {
          return std::visit([](const auto& v) -> const void* { return std::addressof(v); },
                            Traits::storage(*static_cast<const T*>(p)));
        },
        [](void* p) -> void* {
          return std::visit([](auto& v) -> void* { return std::addressof(v); },
                            Traits::storage(*static_cast<T*>(p)));
        },
        [](void* p, std::size_t index) {
          return select_variant(Traits::storage(*static_cast<T*>(p)), index);
        }};
    if constexpr (requires { variant_case_traits<T>::names; }) {
      constexpr auto& names = variant_case_traits<T>::names;
      static_assert(names.size() == std::variant_size_v<S>);
      static_assert(
          [] {
            constexpr auto& labels = variant_case_traits<T>::names;
            for (std::size_t i = 0; i < labels.size(); ++i) {
              if (labels[i].empty())
                return false;
              for (std::size_t j = 0; j < i; ++j)
                if (labels[i] == labels[j])
                  return false;
            }
            return true;
          }(),
          "Variant labels must be nonempty and unique");
      table.names = names;
    }
    return table;
  }
  inline static constexpr auto ops = make_ops();
};
}
