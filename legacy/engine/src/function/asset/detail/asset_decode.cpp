// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "asset_decode.hpp"
#include <gneiss/engine/resource/material/material_description.hpp>
#include <gneiss/engine/resource/mesh/mesh_binary.hpp>
#include <gneiss/engine/function/asset/loaders/mesh_decoder.hpp>
#include <gneiss/engine/function/asset/loaders/texture_decoder.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace gneiss {

using namespace gneiss::detail;

namespace {
bool invalid_prepared_mesh(const mesh_data& mesh) {
  return (mesh.vertices.size() < 3U ||
          (!mesh.normals.empty() && mesh.normals.size() != mesh.vertices.size()) ||
          (!mesh.indices.empty() && (mesh.indices.size() < 3U || mesh.indices.size() % 3U != 0U)) ||
          !std::ranges::all_of(mesh.vertices,
                               [](const auto& v) {
                                 return std::isfinite(v.position.x) &&
                                        std::isfinite(v.position.y) &&
                                        std::isfinite(v.position.z) && std::isfinite(v.uv.x) &&
                                        std::isfinite(v.uv.y);
                               }) ||
          !std::ranges::all_of(mesh.normals,
                               [](const auto& n) {
                                 const auto length =
                                     std::sqrt((n.x * n.x) + (n.y * n.y) + (n.z * n.z));
                                 return std::isfinite(length) && std::abs(length - 1.0F) <= 1.0e-4F;
                               }) ||
          !std::ranges::all_of(mesh.indices, [&](auto i) { return i < mesh.vertices.size(); }));
}
} // namespace

result<decoded_asset, asset_diagnostic>
decode_mesh_asset(const serialization::read_context& context, std::string_view uri,
                  const std::vector<std::byte>& bytes) {
  asset_diagnostic diagnostic;
  const auto failure = [&](error code) {
    diagnostic.error = code;
    if (diagnostic.path.empty())
      diagnostic.path = uri;
    return std::move(diagnostic);
  };
  auto parsed = is_mesh_binary(bytes) ? parse_binary_mesh(bytes) : parse_mesh(context, bytes);
  if (!parsed) {
    diagnostic = std::move(parsed).error();
    return failure(diagnostic.error);
  }
  auto mesh = std::move(*parsed);
  if (invalid_prepared_mesh(mesh))
    return failure(error::invalid_argument);
  const auto size = mesh.data_bytes();
  return decoded_asset{
      .uri = std::string(uri), .sources = {}, .content = std::move(mesh), .bytes = size};
}
result<decoded_asset, asset_diagnostic> decode_texture_asset(std::string_view uri,
                                                             const texture_description& description,
                                                             const std::vector<std::byte>& payload,
                                                             texture_prepare_profile profile) {
  asset_diagnostic diagnostic;
  const auto failure = [&](error code) {
    diagnostic.error = code;
    if (diagnostic.path.empty())
      diagnostic.path = uri;
    return std::move(diagnostic);
  };
  auto parsed = decode_texture_payload(description, payload, profile);
  if (!parsed) {
    diagnostic = std::move(parsed).error();
    return failure(diagnostic.error);
  }
  auto texture = std::move(*parsed);
  auto size = texture.manifest.size() + texture.payload.size();
  for (const auto& level : texture.levels)
    size += level.pixels.size();
  return decoded_asset{
      .uri = std::string(uri), .sources = {}, .content = std::move(texture), .bytes = size};
}

result<decoded_asset, asset_diagnostic>
adopt_material_asset(std::string_view uri, asset_ref<const material_description> material,
                     std::size_t material_bytes) {
  asset_diagnostic diagnostic;
  const auto failure = [&](error code) {
    diagnostic.error = code;
    if (diagnostic.path.empty())
      diagnostic.path = uri;
    return std::move(diagnostic);
  };
  if (!material)
    return failure(error::invalid_argument);
  auto validation = validate_material_description(*material);
  if (validation.error.failed())
    return asset_diagnostic{validation.error, validation.byte_offset, std::move(validation.path),
                            std::move(validation.message)};
  if (material_bytes == 0U) {
    fail(diagnostic, error::invalid_argument, uri, "材质内容大小不得为零");
    return failure(error::invalid_argument);
  }
  auto size = material_bytes;
  for (const auto& dependency : material->texture_uris) {
    if (dependency.size() > std::numeric_limits<std::size_t>::max() - size) {
      fail(diagnostic, error::out_of_memory, uri, "材质大小统计溢出");
      return failure(error::out_of_memory);
    }
    size += dependency.size();
  }
  return decoded_asset{
      .uri = std::string(uri), .sources = {}, .content = std::move(material), .bytes = size};
}

} // namespace gneiss
