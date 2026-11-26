// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/engine/core/base/result.hpp>
#include <gneiss/engine/core/serialization/context.hpp>
#include <gneiss/engine/resource/asset_diagnostic.hpp>
#include <gneiss/engine/resource/mesh/mesh_data.hpp>
namespace gneiss::detail {
[[nodiscard]] result<mesh_data, asset_diagnostic>
parse_mesh(const serialization::read_context& context, const std::vector<std::byte>& bytes);

[[nodiscard]] result<mesh_data, asset_diagnostic>
parse_binary_mesh(const std::vector<std::byte>& bytes);
}
