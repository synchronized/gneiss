// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "cook.h"
#include <filesystem>
namespace gneiss::asset::tools {
struct captured {
  std::filesystem::path path;
  caors::sha256_digest source;
  std::optional<caors::sha256_digest> metadata; // 共享源码库没有独立资产身份。
};
[[nodiscard]] std::optional<std::string> read_input(const std::filesystem::path&,
                                                    std::size_t limit);
[[nodiscard]] std::string hex(const caors::sha256_digest& digest);
[[nodiscard]] caors::sha256_digest digest(const std::string& input);
[[nodiscard]] bool unchanged(std::span<const captured> inputs);
[[nodiscard]] bool publish(const std::filesystem::path& destination, const bundle& built,
                           std::span<const captured> inputs, std::size_t per_file);
}
