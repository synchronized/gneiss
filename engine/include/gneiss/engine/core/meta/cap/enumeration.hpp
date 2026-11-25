// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/meta/cap/type_capability.hpp>

namespace gneiss::meta::cap {
class enumeration_facade;
struct enumeration_metadata_ops;

struct enumeration {
  using ops_type = enumeration_metadata_ops;
  using facade_type = enumeration_facade;
};
template <> inline constexpr bool has_native_slot<enumeration> = true;

/** 固定元数据协议，字段和构造信息由传入类型的注册表保活。 */
struct enumeration_metadata_ops {
  [[nodiscard]] static GNEISS_META_API std::span<const enum_entry>
  entries(const meta::type&) noexcept;
};

class enumeration_facade final : public type_capability_base<enumeration> {
public:
  using type_capability_base::type_capability_base;
  [[nodiscard]] std::span<const enum_entry> entries() const noexcept {
    return enumeration_metadata_ops::entries(type());
  }
};
}
