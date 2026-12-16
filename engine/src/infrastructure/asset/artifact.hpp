// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "infrastructure/reflection/asset_loaders.hpp"
#include "infrastructure/vfs/vfs.hpp"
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
// 可信清单提供物理长度及前部索引摘要。索引绑定独立注册表和各块摘要。
struct package_descriptor {
  std::uint64_t size;
  std::size_t index_size;
  caors::sha256_digest index_digest;
};
class package;
using package_ref = std::shared_ptr<const package>;
class package {
  friend class manager;
  index registry_;
  std::map<key, io::file_handle> files_;
  explicit package(index registry) : registry_(std::move(registry)) {}

public:
  [[nodiscard]] static caors::task<result<package_ref>>
  open_async(io::file_handle file, package_descriptor descriptor, io::bytes registry);
  // 按清单顺序提交固定文件。全部子包通过后才返回可安装的完整候选。
  [[nodiscard]] static caors::task<result<package_ref>>
  open_set_async(io::bytes manifest, caors::sha256_digest trusted,
                 std::vector<io::file_handle> files);
};
struct stream_header {
  io::bytes metadata;
  std::vector<dependency> dependencies;
  std::vector<stream_part> parts;
};
[[nodiscard]] result<std::size_t> prefix_size(std::span<const std::byte> header, std::size_t limit);
[[nodiscard]] result<stream_header> read_prefix(std::span<const std::byte> prefix, caors::guid id,
                                                const source& target);
struct artifact {
  io::bytes metadata, payload;
  std::vector<dependency> dependencies;
  bool decoded{};
};
[[nodiscard]] result<artifact> decode_part(const io::bytes& input, const stream_part& part,
                                           caors::memory_budget* budget);
[[nodiscard]] result<artifact> read_loose(const io::bytes& file, caors::guid id,
                                          const source& target,
                                          caors::memory_budget* decode_budget = nullptr);
[[nodiscard]] result<index> read_index(const io::bytes& bytes, const caors::sha256_digest& trusted);
}
