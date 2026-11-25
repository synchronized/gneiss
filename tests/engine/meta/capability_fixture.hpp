// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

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
  constexpr bool valid() const noexcept { return read && write; }
};

template <int I> struct probe_contract {
  using ops_type = probe_ops;
  using data_type = int;
  struct facade_type : m::cap::type_capability_base<probe_contract> {
    using m::cap::type_capability_base<probe_contract>::type_capability_base;
    const m::cap::binding<probe_contract>* binding = this->selected_binding();
  };
  template <bool Mutable>
    requires(I != 4)
  struct view_type : m::cap::type_capability_view_base<probe_contract, Mutable> {
    using base = m::cap::type_capability_view_base<probe_contract, Mutable>;
    explicit view_type(const base& state) : base(state) {}
    int configuration() const { return this->selected_binding()->data; }
    gneiss::result<int> get() const {
      int value{};
      auto status = this->read([&](const void* address) {
        value = this->selected_binding()->ops.read(address);
        return gneiss::error::success;
      });
      return status.failed() ? gneiss::result<int>{status} : gneiss::result<int>{value};
    }
    gneiss::error set(int value) const
      requires Mutable
    {
      return this->edit([&](void* address) {
        this->selected_binding()->ops.write(address, value);
        return gneiss::error::success;
      });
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

m::type type_from_view_in_other_unit();
}

namespace gneiss::meta::cap {
using capability_test::capability_subject;
using capability_test::first_module;
using capability_test::probe_contract;
using capability_test::probe_model;
using capability_test::second_module;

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
