// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "infrastructure/vfs/vfs.hpp"
#include "resource/asset/catalog.hpp"
#include <caors/base/sha256.h>
#include <map>

namespace gneiss::asset {
enum class error {
  invalid,
  missing,
  removed,
  closed,
  type_mismatch,
  unsupported,
  stale,
  busy,
  read,
  decode,
  budget,
  cancelled,
  corrupt,
  wrong_target,
  bounds
};
template <class T> using result = caors::result<T, error>;
using variant = std::uint32_t;
using key = std::pair<caors::guid, variant>;
struct hashes {
  caors::sha256_digest physical, logical;
  bool operator==(const hashes&) const = default;
};
// 直接登记时 limit 是上限。索引中的产物具有精确长度和两种摘要。
struct source {
  caors::stable_type_id type;
  std::uint64_t revision;
  std::string path;
  std::size_t limit;
  encoding format{encoding::json};
  variant profile{};
  std::optional<hashes> expected{};
  bool operator==(const source&) const = default;
};
struct index {
  std::uint64_t generation;
  std::map<key, source> rows;
};
struct artifact {
  io::bytes metadata, payload;
};
[[nodiscard]] result<artifact> read_loose(const io::bytes& file, caors::guid id,
                                          const source& target);
[[nodiscard]] result<index> read_index(const io::bytes& bytes, const caors::sha256_digest& trusted);
}
