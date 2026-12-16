// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/identity/guid.h>

namespace gneiss::asset {
struct domain {};
// 持久身份只保存 GUID，目标由注册代声明。空值不代表查询过资产是否存在。
template <class T> class ref {
public:
  constexpr ref() noexcept = default;
  explicit constexpr ref(caors::guid id) noexcept : id_(id) {}
  [[nodiscard]] constexpr caors::guid id() const noexcept { return id_; }
  [[nodiscard]] constexpr bool empty() const noexcept { return id_.is_nil(); }
  bool operator==(const ref&) const = default;

private:
  caors::guid id_{};
};
} // namespace gneiss::asset
