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
  bounds,
  wait_cycle,
  retention_cycle
};
template <class T> using result = caors::result<T, error>;
using variant = std::uint32_t;
using key = std::pair<caors::guid, variant>;
enum class requirement : std::uint32_t { reference, required, optional_skip };
enum class binding : std::uint32_t { identity, live, pinned };
enum class stage : std::uint32_t { deferred, before_decode, before_publish };
struct dependency {
  key target;
  caors::stable_type_id type;
  requirement need{requirement::reference};
  binding ownership{binding::identity};
  stage when{stage::deferred};
  bool operator==(const dependency&) const = default;
};
[[nodiscard]] bool valid_dependencies(std::span<const dependency> deps);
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
  std::vector<dependency> dependencies{};
  bool operator==(const source&) const = default;
};
struct index {
  std::uint64_t generation;
  std::map<key, source> rows;
};
struct artifact {
  io::bytes metadata, payload;
  std::vector<dependency> dependencies;
};
[[nodiscard]] result<artifact> read_loose(const io::bytes& file, caors::guid id,
                                          const source& target);
[[nodiscard]] result<index> read_index(const io::bytes& bytes, const caors::sha256_digest& trusted);
}
