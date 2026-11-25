// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

#include <gneiss/engine/core/meta/capabilities/binding.hpp>
#include <gneiss/engine/core/meta/object.hpp>
#include <gneiss/engine/core/meta/ops/associative_ops.hpp>
#include <gneiss/engine/core/meta/ops/optional_ops.hpp>
#include <gneiss/engine/core/meta/ops/reference_ops.hpp>
#include <gneiss/engine/core/meta/ops/representation_ops.hpp>
#include <gneiss/engine/core/meta/ops/sequence_ops.hpp>
#include <gneiss/engine/core/meta/ops/value_ops.hpp>
#include <gneiss/engine/core/meta/ops/variant_ops.hpp>
#include <gneiss/engine/core/traits/type_identity.hpp>

#include <cstddef>
#include <memory>
#include <variant>

namespace gneiss::meta {
/** 每个 C++ 类型共享的静态只读表；不持有实例，类别由 variant 唯一确定。 */
struct type_ops {
  using category_ops =
      std::variant<std::monostate, const scalar_ops*, const sequence_ops*, const associative_ops*,
                   const optional_ops*, const reference_ops*, const variant_ops*>;

  bool enumeration = false;
  bool empty = false;
  gneiss::type_id id{};
  gneiss::guid guid{};
  std::size_t size{};
  std::size_t alignment{};
  void (*destroy)(void*) noexcept {};
  void (*relocate_nothrow)(void*, void*) noexcept {};
  void (*default_construct)(void*){};
  void (*copy_construct)(void*, const void*){};
  void (*move_assign)(void*, void*){};
  void (*copy_assign)(void*, const void*){};
  const value_ops* values{};
  const representation_ops* representation{};
  cap::binding_detail::query_function query_static_capability{};
  category_ops category;
  template <class Ops> const Ops* get() const noexcept {
    if constexpr (std::is_same_v<Ops, value_ops>) {
      return values;
    } else if constexpr (std::is_same_v<Ops, representation_ops>) {
      return representation;
    } else {
      const auto* p = std::get_if<const Ops*>(&category);
      return p ? *p : nullptr;
    }
  }
  type_kind kind() const noexcept {
    if (empty)
      return type_kind::empty;
    return std::visit(
        []([[maybe_unused]] auto p) {
          using P = decltype(p);
          if constexpr (std::is_same_v<P, std::monostate>)
            return type_kind::object;
          else if constexpr (std::is_same_v<P, const scalar_ops*>)
            return type_kind::scalar;
          else if constexpr (std::is_same_v<P, const sequence_ops*>)
            return type_kind::sequence;
          else if constexpr (std::is_same_v<P, const associative_ops*>)
            return type_kind::associative;
          else if constexpr (std::is_same_v<P, const optional_ops*>)
            return type_kind::optional;
          else if constexpr (std::is_same_v<P, const reference_ops*>)
            return type_kind::reference;
          else
            return type_kind::variant;
        },
        category);
  }
  value_kind scalar_kind() const noexcept {
    auto* p = get<scalar_ops>();
    return p ? p->kind : value_kind::invalid;
  }
  const type_ops* element_ops() const {
    return std::visit(
        [](auto p) -> const type_ops* {
          using P = decltype(p);
          if constexpr (std::is_same_v<P, std::monostate> || std::is_same_v<P, const scalar_ops*> ||
                        std::is_same_v<P, const variant_ops*>)
            return nullptr;
          else
            return &p->element();
        },
        category);
  }
  const type_ops& element() const { return *element_ops(); }
};
namespace detail {
/** 遍历全部叶类型；variant 的每个分支都必须满足注册约束。 */
template <class F>
error visit_type_leaves(const type_ops& access, const F& check, std::size_t depth = 0) {
  if (depth > 64)
    return error::invalid_argument;
  if (const auto* variant = access.get<variant_ops>()) {
    for (const auto* child : variant->alternatives) {
      auto status = visit_type_leaves(*child, check, depth + 1);
      if (status.failed())
        return status;
    }
    return error::success;
  }
  if (const auto* child = access.element_ops())
    return visit_type_leaves(*child, check, depth + 1);
  return check(access);
}

template <class T> const type_ops& ops_of() {
  using sequence_adapter =
      cap::binding_detail::builtin_traits_t<T, cap::sequence, sequence_traits<T>>;
  using representation_adapter =
      cap::binding_detail::builtin_traits_t<T, cap::representation, representation_traits<T>>;
  using entries =
      decltype(cap::binding_detail::normalize<T>(cap::binding_detail::declared_entries<T>{}));
  static_assert(!cap::binding_detail::declares<cap::sequence>(entries{}) ||
                sequence_adapter::enabled);
  static_assert(!cap::binding_detail::declares<cap::representation>(entries{}) ||
                representation_adapter::enabled);
  if constexpr (!std::is_same_v<sequence_adapter, sequence_traits<T>>)
    static_assert(sequence_adapter::enabled &&
                  std::is_same_v<T, typename sequence_adapter::value_type>);
  if constexpr (!std::is_same_v<representation_adapter, representation_traits<T>>)
    static_assert(representation_adapter::enabled &&
                  std::is_same_v<T, typename representation_adapter::value_type>);
  static_assert(int(sequence_adapter::enabled) + int(associative_traits<T>::enabled) +
                        int(optional_traits<T>::enabled) + int(reference_traits<T>::enabled) +
                        int(variant_traits<T>::enabled) <=
                    1,
                "Conflicting reflection categories");
  static const type_ops table = [] {
    type_ops ops;
    ops.empty = std::is_same_v<T, std::monostate>;
    ops.id = runtime_type_of<T>();
    ops.query_static_capability = cap::binding_detail::query_for<T>;
    if constexpr (!std::is_void_v<T> && std::is_destructible_v<T>) {
      ops.size = sizeof(T);
      ops.alignment = alignof(T);
      ops.destroy = [](void* p) noexcept { std::destroy_at(static_cast<T*>(p)); };
      if constexpr (std::is_nothrow_move_constructible_v<T> && std::is_nothrow_destructible_v<T>)
        ops.relocate_nothrow = [](void* dst, void* src) noexcept {
          auto* object = static_cast<T*>(src);
          std::construct_at(static_cast<T*>(dst), std::move(*object));
          std::destroy_at(object);
        };
      if constexpr (std::is_default_constructible_v<T>)
        ops.default_construct = [](void* p) { std::construct_at(static_cast<T*>(p)); };
      if constexpr (std::is_copy_constructible_v<T>)
        ops.copy_construct = [](void* p, const void* source) {
          std::construct_at(static_cast<T*>(p), *static_cast<const T*>(source));
        };
    }
    ops.guid = type_identity<scalar_storage<T>>::guid();
    ops.enumeration = std::is_enum_v<T>;
    if constexpr (representation_adapter::enabled)
      ops.representation = &representation_ops_of<T, representation_adapter>();
    if constexpr (value_traits<T>::enabled)
      ops.values = &value_ops_of<T>();
    if constexpr (std::is_copy_assignable_v<T>)
      ops.copy_assign = [](void* p, const void* v) {
        *static_cast<T*>(p) = *static_cast<const T*>(v);
      };
    if constexpr (std::is_move_assignable_v<T>)
      ops.move_assign = [](void* p, void* v) {
        *static_cast<T*>(p) = std::move(*static_cast<T*>(v));
      };
    if constexpr (reflected_value_kind<T>() != value_kind::invalid)
      ops.category = &scalar_ops_of<T>();
    else if constexpr (variant_traits<T>::enabled)
      ops.category = &variant_ops_of<T>();
    else if constexpr (sequence_adapter::enabled)
      ops.category = &sequence_ops_of<T, sequence_adapter>();
    else if constexpr (associative_traits<T>::enabled)
      ops.category = &associative_ops_of<T>();
    else if constexpr (optional_traits<T>::enabled)
      ops.category = &optional_ops_of<T>();
    else if constexpr (reference_traits<T>::enabled)
      ops.category = &reference_ops_of<T>();
    return ops;
  }();
  return table;
}
}

} // namespace gneiss::meta
