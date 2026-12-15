// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "cook.hpp"
namespace gneiss::asset::tools {
struct logical_chunk {
  semantic usage;
  io::bytes bytes;
};
struct logical_artifact {
  caors::stable_type_id type;
  key identity;
  encoding format;
  io::bytes payload;
  std::vector<dependency> dependencies;
  bool deflate{};
  std::vector<logical_chunk> chunks{};
};
[[nodiscard]] caors::sha256_digest fingerprint(const source_input& input, const recipe& settings,
                                               caors::stable_type_id type,
                                               std::span<const dependency> ordered,
                                               std::span<const caors::sha256_digest> pinned);
[[nodiscard]] outcome<product_ref> write_loose(const logical_artifact& scene,
                                               caors::sha256_digest signature);
[[nodiscard]] outcome<bundle> pack(std::map<key, product_ref> products, encoding format,
                                   std::uint64_t revision);
}
