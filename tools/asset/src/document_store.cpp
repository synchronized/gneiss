// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "document_store.hpp"
#include "journal.hpp"
#include <caors/serialization/json.h>
namespace gneiss::asset::tools {
namespace {
constexpr std::size_t maximum = 64u << 20;
std::optional<scene::document_kind> kind(std::string_view bytes) {
  auto data = caors::serialization::json::decode(bytes);
  if (!data)
    return {};
  auto doc = scene::read_document(*data);
  if (!doc)
    return {};
  return doc->kind;
}
bool valid(std::string_view previous, std::string_view next) {
  auto target = kind(next);
  return target && (previous.empty() || kind(previous) == target);
}
}
bool stage_document(const std::filesystem::path& path, const std::string& previous,
                    const scene::author_document& doc) {
  auto data = scene::encode(doc);
  if (!data)
    return false;
  auto bytes = caors::serialization::json::encode(*data);
  return bytes &&
         detail::stage(path, previous, std::string(bytes->data(), bytes->size()), maximum, valid);
}
bool recover_document(const std::filesystem::path& path) {
  return detail::recover(path, maximum, valid);
}
}
