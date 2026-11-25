// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/asset/cap/reference.hpp>
#include <gneiss/engine/core/meta/cap/representation/model.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>

namespace gneiss::asset {
/** 带目标类型的持久弱身份。nil 表示空引用，复制只复制 GUID。 */
template <class T> class ref {
public:
  constexpr ref() noexcept = default;
  explicit constexpr ref(guid id) noexcept : id_(id) {}
  [[nodiscard]] constexpr guid id() const noexcept { return id_; }
  friend constexpr bool operator==(const ref&, const ref&) = default;

private:
  guid id_;
};
}

namespace gneiss::meta::cap {
template <class T> struct representation_traits<asset::ref<T>> {
  using value_type = asset::ref<T>;
  using representation_type = guid;
  static constexpr bool enabled = true;
  static guid encode(value_type input) noexcept { return input.id(); }
  static value_type decode(guid id) noexcept { return value_type{id}; }
};

template <class T> struct model<asset::cap::reference, asset::ref<T>> {
  using value_type = asset::ref<T>;
  inline static constexpr asset::cap::reference::ops_type ops{
      [](const registry_ref& registry) { return resolve<T>(registry); },
      [](const void* p) { return static_cast<const value_type*>(p)->id(); },
      [](void* p, guid id) { *static_cast<value_type*>(p) = value_type{id}; }};
};

template <class T> struct static_capability_traits<asset::ref<T>> {
  using type = capability_list<asset::cap::reference>;
};
}
