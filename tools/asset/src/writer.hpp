// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "cook.hpp"
namespace gneiss::asset::tools {
struct logical_scene {
  caors::stable_type_id type;
  key identity;
  encoding format;
  io::bytes payload;
  std::vector<dependency> dependencies;
  bool deflate{};
};
[[nodiscard]] caors::sha256_digest fingerprint(const scene_input& input, const recipe& settings,
                                               caors::stable_type_id type,
                                               std::span<const dependency> ordered);
[[nodiscard]] outcome<product_ref> write_loose(const logical_scene& scene,
                                               caors::sha256_digest signature);
[[nodiscard]] outcome<bundle> pack(std::map<key, product_ref> products, caors::stable_type_id type,
                                   encoding format, std::uint64_t revision);
}
