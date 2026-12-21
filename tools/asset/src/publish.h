// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "cook.h"
#include <filesystem>
namespace gneiss::asset::tools {
struct captured {
  std::filesystem::path path;
  caors::sha256_digest source, metadata;
};
[[nodiscard]] std::optional<std::string> read_input(const std::filesystem::path&,
                                                    std::size_t limit);
[[nodiscard]] caors::sha256_digest digest(const std::string& input);
[[nodiscard]] bool publish(const std::filesystem::path& destination, const bundle& built,
                           std::span<const captured> inputs, std::size_t per_file);
}
