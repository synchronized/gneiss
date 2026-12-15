// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/base/type_id.hpp>

#include <concepts>
#include <exception>
#include <type_traits>

namespace gneiss::meta::cap {
template <class C> inline constexpr bool has_native_slot = false;
/** 能力身份由 Contract 确定，多个能力可以共享同一操作表布局。 */
template <class C>
concept contract = requires {
  typename C::ops_type;
  typename C::facade_type;
};

template <class C>
concept extension_contract = contract<C> && !has_native_slot<C>;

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

template <class Ops>
concept capability_ops = requires(const Ops& ops) {
  { ops.valid() } noexcept -> std::same_as<bool>;
};
template <class C> [[nodiscard]] type_id capability_id() noexcept {
  return runtime_type_of<std::remove_cvref_t<C>>();
}
template <class C, class Traits> struct capability_model;
template <class C, class T> using default_traits_t = typename C::template traits_type<T>;
/** 显式选择领域 Traits，类型所有者和模块可独立选择适配。 */
template <class C, class Traits> struct capability_binding {};
namespace binding_detail {
template <class C, class T, class Traits> struct traits_model {
  static_assert(Traits::enabled, "Explicit capability traits must be enabled");
  static_assert(std::is_same_v<typename Traits::value_type, T>, "Capability traits type mismatch");
  using value_type = T;
  inline static constexpr auto ops = capability_model<C, Traits>::ops;
};
}
template <class C, class T>
struct model : binding_detail::traits_model<C, T, default_traits_t<C, T>> {};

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

template <class T, class C> struct entry_for {
  using type = provides<C, model<C, T>>;
};
template <class T, class C, class M> struct entry_for<T, provides<C, M>> {
  using type = provides<C, M>;
};
template <class T, class C, class Traits> struct entry_for<T, capability_binding<C, Traits>> {
  using type = provides<C, traits_model<C, T, Traits>>;
};
template <class T, class... E>
auto normalize(capability_list<E...>) -> capability_list<typename entry_for<T, E>::type...>;

template <class C, class M> inline constexpr binding<C> default_binding{M::ops, {}};
template <class C, class M> constexpr const binding<C>& static_binding() {
  if constexpr (requires { M::binding; }) {
    static_assert(std::is_same_v<decltype((M::binding)), const binding<C>&>);
    return M::binding;
  } else
    return default_binding<C, M>;
}

template <class T>
using declared_entries = decltype(models_for<T>(typename capability_modules<T>::type{}));

// 显式声明经过同一套 entry_for 归一化，再按 Contract 选 Model。
template <class C, class List> struct declared_model;
template <class C> struct declared_model<C, capability_list<>> {
  using type = void;
};
template <class C, class M, class... Rest>
struct declared_model<C, capability_list<provides<C, M>, Rest...>> {
  using type = M;
};
template <class C, class First, class... Rest>
struct declared_model<C, capability_list<First, Rest...>>
    : declared_model<C, capability_list<Rest...>> {};

template <class T, class C, class Entries>
using native_model_t =
    std::conditional_t<!std::is_void_v<typename declared_model<C, Entries>::type>,
                       typename declared_model<C, Entries>::type,
                       std::conditional_t<default_traits_t<C, T>::enabled, model<C, T>, void>>;

template <class T, class C, class M> constexpr const binding<C>& checked_binding() {
  static_assert(std::is_same_v<typename M::value_type, T>, "Capability model type mismatch");
  static_assert(capability_ops<typename C::ops_type>);
  constexpr auto& selected = static_binding<C, M>();
  // 优先在编译期拒绝缺失的操作。插桩后的函数地址若不能在常量表达式中比较，
  // 则在交付同一张静态表前执行相同的检查。
  if constexpr (requires { typename std::bool_constant<selected.ops.valid()>; }) {
    static_assert(selected.ops.valid());
  } else if (!selected.ops.valid()) {
    std::terminate();
  }
  return selected;
}

template <class E>
using custom_entry = std::conditional_t<has_native_slot<typename E::capability>, capability_list<>,
                                        capability_list<E>>;

template <class T, class Entry> const void* query_binding(gneiss::type_id id) noexcept {
  using C = typename Entry::capability;
  using Model = typename Entry::model;
  const auto& selected = checked_binding<T, C, Model>();
  return id == capability_id<C>() ? &selected : nullptr;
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
constexpr query_function custom_query(capability_list<Entries...>) noexcept {
  if constexpr (sizeof...(Entries) == 0)
    return nullptr;
  else
    return [](gneiss::type_id id) noexcept {
      return query_list<T>(id, capability_list<Entries...>{});
    };
}

template <class T, class... Entries>
constexpr query_function make_query(capability_list<Entries...>) {
  static_assert(((count<typename Entries::capability, Entries...> == 1) && ...),
                "Duplicate static capability contract");
  static_assert(((!has_native_slot<typename Entries::capability> || requires {
                   typename Entries::capability::template traits_type<T>;
                 }) && ...), "Registry metadata capabilities are supplied by the type descriptor");
  return custom_query<T>(typename concat<custom_entry<Entries>...>::type{});
}
template <class T>
inline constexpr query_function query_for =
    binding_detail::make_query<T>(decltype(binding_detail::normalize<T>(declared_entries<T>{})){});
}
}
