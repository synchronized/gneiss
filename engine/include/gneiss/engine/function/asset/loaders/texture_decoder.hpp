// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/engine/core/base/result.hpp>
#include <gneiss/engine/core/serialization/context.hpp>
#include <gneiss/engine/export.hpp>
#include <gneiss/engine/resource/asset_diagnostic.hpp>
#include <gneiss/engine/resource/texture/texture_data.hpp>
#include <gneiss/engine/resource/texture/texture_description.hpp>
namespace gneiss::detail {
[[nodiscard]] GNEISS_ENGINE_API result<texture_description, asset_diagnostic>
parse_texture(const serialization::read_context& context, const std::vector<std::byte>& bytes);
[[nodiscard]] result<texture_data, asset_diagnostic>
decode_texture_payload(const texture_description& source, const std::vector<std::byte>& image_bytes,
                       texture_prepare_profile profile);
}
