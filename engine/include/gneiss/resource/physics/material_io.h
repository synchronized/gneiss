// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/meta/registry_builder.h>
#include <gneiss/infrastructure/reflection/generation.h>
#include <gneiss/resource/physics/material.h>
namespace gneiss {
[[nodiscard]] bool register_material(caors::meta::registry_builder& types);
[[nodiscard]] std::optional<physics_material> read_material(const reflection_generation& generation,
                                                            std::span<const std::byte> bytes,
                                                            asset::encoding format);
}
