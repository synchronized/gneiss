// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "infrastructure/reflection/generation.hpp"
#include <caors/meta/registry_builder.h>
namespace gneiss {
// 纯数据，密度单位为千克每立方米。注册与读取均不需要物理世界。
struct physics_material {
  float friction{0.5f};
  float restitution{};
  float density{1000.f};
};
[[nodiscard]] bool register_material(caors::meta::registry_builder& types);
[[nodiscard]] std::optional<physics_material> read_material(const reflection_generation& generation,
                                                            std::span<const std::byte> bytes,
                                                            asset::encoding format);
}
