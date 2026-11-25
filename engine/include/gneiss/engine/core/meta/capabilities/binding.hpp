// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/base/type_id.hpp>

#include <type_traits>

namespace gneiss::meta::cap {
/** 能力身份由 Contract 确定，多个能力可以共享同一操作表布局。 */
template <class C>
concept contract = requires {
  typename C::ops_type;
  typename C::facade_type;
};

namespace binding_detail {
struct no_data {};
template <class C, class = void> struct binding_data {
  using type = no_data;
};
template <class C> struct binding_data<C, std::void_t<typename C::data_type>> {
  using type = typename C::data_type;
};
}

template <contract C> struct binding {
  typename C::ops_type ops;
  typename binding_detail::binding_data<C>::type data{};
};

template <class C, class T> struct model;
template <class... Entries> struct capability_list {};
template <class C, class Model> struct provides {
  using capability = C;
  using model = Model;
};

/** 集成层在原生类型的适配头中声明参与静态装配的模块。 */
template <class T> struct capability_modules {
  using type = capability_list<>;
};
template <class Module, class T> struct capability_models {
  using type = capability_list<>;
};
/** 类型所有者可为模板族直接声明能力。 */
template <class T> struct static_capability_traits {
  using type = capability_list<>;
};

namespace binding_detail {
template <class... Lists> struct concat;
template <> struct concat<> {
  using type = capability_list<>;
};
template <class... Entries> struct concat<capability_list<Entries...>> {
  using type = capability_list<Entries...>;
};
template <class... A, class... B, class... Lists>
struct concat<capability_list<A...>, capability_list<B...>, Lists...>
    : concat<capability_list<A..., B...>, Lists...> {};

template <class T, class... Modules>
auto models_for(capability_list<Modules...>) ->
    typename concat<typename static_capability_traits<T>::type,
                    typename capability_models<Modules, T>::type...>::type;

template <class T, class Entry> const void* query_binding(gneiss::type_id id) noexcept {
  using C = typename Entry::capability;
  using Model = typename Entry::model;
  static_assert(std::is_same_v<typename Model::value_type, T>);
  static_assert(std::is_same_v<decltype((Model::binding)), const binding<C>&>);
  static_assert(Model::binding.ops.valid());
  return id == runtime_type_of<C>() ? &Model::binding : nullptr;
}

template <class T, class... Entries>
const void* query_list(gneiss::type_id id, capability_list<Entries...>) noexcept {
  const void* found = nullptr;
  (void)((found = query_binding<T, Entries>(id)) || ...);
  return found;
}

template <class C, class... Entries>
inline constexpr int count = (0 + ... + int(std::is_same_v<C, typename Entries::capability>));

using query_function = const void* (*)(gneiss::type_id) noexcept;
template <class T, class... Entries>
constexpr query_function make_query(capability_list<Entries...>) noexcept {
  static_assert(((count<typename Entries::capability, Entries...> == 1) && ...),
                "Duplicate static capability contract");
  if constexpr (sizeof...(Entries) == 0)
    return nullptr;
  else
    return [](gneiss::type_id id) noexcept {
      return query_list<T>(id, capability_list<Entries...>{});
    };
}

template <class T>
inline constexpr query_function query_for =
    make_query<T>(decltype(models_for<T>(typename capability_modules<T>::type{})){});
}
}
