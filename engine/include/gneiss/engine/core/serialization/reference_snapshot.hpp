// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/meta/capabilities/type_capability.hpp>
#include <gneiss/engine/core/meta/instance.hpp>

namespace gneiss::serialization::cap {
class reference_snapshot_facade;
template <meta::access_mode Access> class basic_reference_snapshot_view;

/** 被引用对象提供可持久化的外部引用描述；恢复由调用方的解析器负责。 */
struct reference_snapshot {
  struct ops_type {
    result<asset_reference_value> (*capture)(guid, const void*){};
    [[nodiscard]] constexpr bool valid() const noexcept { return capture != nullptr; }
  };
  using facade_type = reference_snapshot_facade;
  template <meta::access_mode Access> using view_type = basic_reference_snapshot_view<Access>;
};

class reference_snapshot_facade final : public meta::cap::type_capability_base<reference_snapshot> {
public:
  using type_capability_base::type_capability_base;
};

template <meta::access_mode Access>
class basic_reference_snapshot_view final
    : public meta::cap::type_capability_view_base<reference_snapshot, Access> {
  using base = meta::cap::type_capability_view_base<reference_snapshot, Access>;

public:
  explicit basic_reference_snapshot_view(const base& binding) : base(binding) {}

  [[nodiscard]] result<asset_reference_value> capture() const {
    if (!*this)
      return error::invalid_state;
    return this->selected_binding()->ops.capture(this->type().guid(), this->data());
  }
};
}
