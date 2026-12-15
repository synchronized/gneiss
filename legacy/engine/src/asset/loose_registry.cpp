// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "core/binary_reader.hpp"
#include "core/binary_writer.hpp"
#include <algorithm>
#include <cstring>
#include <gneiss/engine/asset/loose_registry.hpp>
#include <gneiss/engine/asset/type_guids.hpp>
#include <limits>
#include <memory>
#include <yyjson.h>

namespace gneiss::asset {
namespace {
constexpr std::uint32_t magic = 0x524c4e47; // GNLR
constexpr std::size_t entry_bytes = 16 + 16 + 4 + 4 + 8 + 32 + 4;
error validate(const loose_entry& entry, guid previous) {
  if (entry.id <= previous || entry.payload.size == 0)
    return error::invalid_argument;
  if (entry.schema != 1)
    return error::unsupported;
  switch (entry.encoding) {
  case loose_encoding::material_json:
    if (entry.type == material_type_guid)
      return error::success;
    break;
  case loose_encoding::png:
  case loose_encoding::ktx2:
    if (entry.type == texture_type_guid)
      return error::success;
    break;
  }
  return error::unsupported;
}
std::string hex(const sha256_digest& digest) {
  constexpr std::string_view digits = "0123456789abcdef";
  std::string text;
  text.reserve(64);
  for (auto byte : digest) {
    auto value = std::to_integer<unsigned>(byte);
    text += digits[value >> 4];
    text += digits[value & 15];
  }
  return text;
}
// 当前唯一必需边为材质到纹理。目标类型和叶节点约束也排除了环。
error validate_dependencies(std::span<const loose_entry> entries) {
  for (const auto& entry : entries) {
    if (entry.required.size() > 5 || (!entry.required.empty() && entry.type != material_type_guid))
      return error::invalid_argument;
    guid previous;
    for (const auto id : entry.required) {
      if (id <= previous)
        return error::invalid_argument;
      previous = id;
      const auto target = std::ranges::lower_bound(entries, id, {}, &loose_entry::id);
      if (target == entries.end() || target->id != id)
        return error::not_found;
      if (target->type != texture_type_guid)
        return error::invalid_argument;
    }
  }
  return error::success;
}
std::string_view json_string(yyjson_val* value) {
  if (!yyjson_is_str(value))
    return {};
  return {yyjson_get_str(value), yyjson_get_len(value)};
}
} // namespace
std::string loose_object::path() const { return "objects/" + hex(digest); }

result<std::vector<std::byte>> encode_loose_registry(std::span<const loose_entry> entries) {
  if (entries.size() > UINT32_MAX)
    return error::invalid_argument;
  std::vector<std::byte> bytes;
  binary_writer out{bytes};
  out.write_u32_le(magic);
  out.write_u32_le(2);
  out.write_u32_le(static_cast<std::uint32_t>(entries.size()));
  guid previous;
  for (const auto& entry : entries) {
    if (auto status = validate(entry, previous); status.failed())
      return status;
    previous = entry.id;
    out.write_bytes(std::as_bytes(std::span{entry.id.bytes()}));
    out.write_bytes(std::as_bytes(std::span{entry.type.bytes()}));
    out.write_u32_le(entry.schema);
    out.write_u32_le(static_cast<std::uint32_t>(entry.encoding));
    out.write_u64_le(entry.payload.size);
    out.write_bytes(entry.payload.digest);
    if (entry.required.size() > 5)
      return error::invalid_argument;
    out.write_u32_le(static_cast<std::uint32_t>(entry.required.size()));
    for (auto id : entry.required)
      out.write_bytes(std::as_bytes(std::span{id.bytes()}));
  }
  if (auto status = validate_dependencies(entries); status.failed())
    return status;
  return bytes;
}
result<std::vector<loose_entry>> decode_loose_registry(std::span<const std::byte> bytes) {
  binary_reader in{bytes};
  auto signature = in.read_u32_le();
  auto version = in.read_u32_le();
  auto count = in.read_u32_le();
  if (!count || *signature != magic)
    return error::invalid_argument;
  if (*version != 2)
    return error::unsupported;
  if (in.remaining() / entry_bytes < *count)
    return error::invalid_argument;
  std::vector<loose_entry> entries;
  entries.reserve(*count);
  const auto read_guid = [&] {
    guid::byte_array value;
    std::memcpy(value.data(), in.read_bytes(value.size())->data(), value.size());
    return guid{value};
  };
  guid previous;
  for (std::uint32_t i = 0; i < *count; ++i) {
    if (in.remaining() < entry_bytes)
      return error::invalid_argument;
    loose_entry entry{read_guid(),
                      read_guid(),
                      *in.read_u32_le(),
                      static_cast<loose_encoding>(*in.read_u32_le()),
                      {}};
    entry.payload.size = *in.read_u64_le();
    auto digest = *in.read_bytes(entry.payload.digest.size());
    std::ranges::copy(digest, entry.payload.digest.begin());
    const auto edges = *in.read_u32_le();
    if (edges > 5 || edges > in.remaining() / 16)
      return error::invalid_argument;
    for (std::uint32_t edge = 0; edge < edges; ++edge)
      entry.required.push_back(read_guid());
    if (auto status = validate(entry, previous); status.failed())
      return status;
    previous = entry.id;
    entries.push_back(std::move(entry));
  }
  if (in.remaining() != 0)
    return error::invalid_argument;
  if (auto status = validate_dependencies(entries); status.failed())
    return status;
  return entries;
}
std::string encode_loose_manifest(const loose_object& registry) {
  const auto digest = hex(registry.digest);
  return "{\"format_version\":1,\"registry\":{\"uri\":\"" + registry.path() +
         "\",\"size\":" + std::to_string(registry.size) + ",\"sha256\":\"" + digest + "\"}}\n";
}
result<loose_object> decode_loose_manifest(std::span<const std::byte> bytes) {
  const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc{
      yyjson_read(reinterpret_cast<const char*>(bytes.data()), bytes.size(), 0), yyjson_doc_free};
  auto* root = yyjson_doc_get_root(doc.get());
  auto* version = yyjson_obj_get(root, "format_version");
  auto* record = yyjson_obj_get(root, "registry");
  if (!yyjson_is_obj(root) || yyjson_obj_size(root) != 2 || !yyjson_is_uint(version) ||
      !yyjson_is_obj(record) || yyjson_obj_size(record) != 3)
    return error::invalid_argument;
  if (yyjson_get_uint(version) != 1)
    return error::unsupported;
  auto* size = yyjson_obj_get(record, "size");
  auto digest = json_string(yyjson_obj_get(record, "sha256"));
  if (digest.size() != 64 || !yyjson_is_uint(size) || yyjson_get_uint(size) < 12)
    return error::invalid_argument;
  loose_object object{yyjson_get_uint(size), {}};
  constexpr std::string_view digits = "0123456789abcdef";
  for (std::size_t i = 0; i < object.digest.size(); ++i) {
    const auto hi = digits.find(digest[i * 2]);
    const auto lo = digits.find(digest[i * 2 + 1]);
    if (hi == digits.npos || lo == digits.npos)
      return error::invalid_argument;
    object.digest[i] = static_cast<std::byte>(hi * 16 + lo);
  }
  if (json_string(yyjson_obj_get(record, "uri")) != object.path())
    return error::invalid_argument;
  return object;
}
} // namespace gneiss::asset
