// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include "gneiss_meta_capability_fixture_export.h"

#include <gneiss/engine/core/meta/capabilities/type_capability.hpp>

namespace capability_test {
namespace m = gneiss::meta;
struct capability_subject {
  static constexpr auto type_guid = gneiss::guid::from_bytes({130, 1});
  int value = 0;
};
struct first_module {};
struct second_module {};

struct probe_ops {
  int (*read)(const void*);
  void (*write)(void*, int);
  constexpr bool valid() const noexcept { return read != nullptr; }
};

template <int I, class T> struct probe_traits {
  static constexpr bool enabled = false;
};
template <class E, class A> struct probe_traits<1, std::vector<E, A>> {
  using value_type = std::vector<E, A>;
  static constexpr bool enabled = true;
  static int read(const value_type& values) { return values.empty(); }
};
template <class T> struct multiple_traits {
  using value_type = T;
  static constexpr bool enabled = true;
  static int read(const T& values) { return values.size() > 1; }
};
template <int I, class Config = int> struct probe_contract {
  using ops_type = probe_ops;
  using data_type = Config;
  template <class T> using traits_type = probe_traits<I, T>;
  struct facade_type : m::cap::type_capability_base<probe_contract> {
    using m::cap::type_capability_base<probe_contract>::type_capability_base;
    const m::cap::binding<probe_contract>* binding = this->selected_binding();
  };
  template <m::access_mode Access>
    requires(I != 4)
  struct view_type : m::cap::type_capability_view_base<probe_contract, Access> {
    using base = m::cap::type_capability_view_base<probe_contract, Access>;
    explicit view_type(const base& state) : base(state) {}
    const Config& configuration() const { return this->selected_binding()->data; }
    gneiss::result<int> get() const {
      if (!*this)
        return gneiss::error::invalid_state;
      return this->selected_binding()->ops.read(this->data());
    }
    gneiss::error set(int value) const
      requires m::mutable_access<Access>
    {
      if (!*this)
        return gneiss::error::invalid_state;
      if (!this->selected_binding()->ops.write)
        return gneiss::error::unsupported;
      this->selected_binding()->ops.write(this->data(), value);
      return gneiss::error::success;
    }
  };
};

template <int I> struct probe_model {
  using value_type = capability_subject;
  inline static constexpr probe_ops ops{
      [](const void* address) { return static_cast<const capability_subject*>(address)->value; },
      [](void* address, int value) { static_cast<capability_subject*>(address)->value = value; },
  };
  inline static constexpr m::cap::binding<probe_contract<I>> binding{ops, I};
};

using subject_sequence = std::vector<capability_subject>;
GNEISS_CAPABILITY_FIXTURE_API m::type sequence_type_from_module();
}

namespace gneiss::meta::cap {
using capability_test::capability_subject;
using capability_test::first_module;
using capability_test::probe_contract;
using capability_test::probe_model;
using capability_test::second_module;

// 集成层只为本夹具的元素族启用模块；两份适配分别覆盖任意 allocator。
template <class A> struct capability_modules<std::vector<capability_subject, A>> {
  using type = capability_list<first_module, second_module>;
};
template <int I, class Traits> struct capability_model<probe_contract<I>, Traits> {
  inline static constexpr capability_test::probe_ops ops{
      [](const void* p) {
        return Traits::read(*static_cast<const typename Traits::value_type*>(p));
      },
      nullptr};
};
template <class E, class A> struct capability_models<first_module, std::vector<E, A>> {
  using type = capability_list<probe_contract<1>>;
};
template <class E, class A> struct capability_models<second_module, std::vector<E, A>> {
  using type = capability_list<
      capability_binding<probe_contract<2>, capability_test::multiple_traits<std::vector<E, A>>>>;
};

template <> struct capability_modules<capability_subject> {
  using type = capability_list<first_module, second_module>;
};
template <> struct capability_models<first_module, capability_subject> {
  using type = capability_list<provides<probe_contract<1>, probe_model<1>>>;
};
template <> struct capability_models<second_module, capability_subject> {
  using type = capability_list<provides<probe_contract<2>, probe_model<2>>>;
};
template <> struct static_capability_traits<capability_subject> {
  using type = capability_list<provides<probe_contract<4>, probe_model<4>>>;
};
template <int I> struct model<probe_contract<I>, capability_subject> : probe_model<I> {};
}
