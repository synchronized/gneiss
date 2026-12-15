// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "pipeline.hpp"
#include <caors/identity/guid.h>
#include <filesystem>
#include <map>
#include <string>

namespace gneiss::asset::tools {
struct mapping {
  caors::guid asset;
  bool removed{};
  bool operator==(const mapping&) const = default;
};
struct identities {
  caors::guid source;
  std::uint64_t revision{};
  std::map<std::string, mapping> entries;
  bool operator==(const identities&) const = default;
};
// 仅接受提供方保证稳定的局部键。消失的键留墓碑，再出现须由上层显式处理。
[[nodiscard]] outcome<identities> reconcile(const identities& previous,
                                            std::span<const std::string> keys);
[[nodiscard]] std::optional<identities> parse_identities(std::string_view text);
[[nodiscard]] std::string encode_identities(const identities& value);
// 宿主须在单写者窗口内串行提交。恢复只接受与日志中旧、新内容之一精确匹配的现场。
[[nodiscard]] bool stage_identity(const std::filesystem::path& path, const identities& previous,
                                  const identities& candidate);
[[nodiscard]] bool recover_identity(const std::filesystem::path& path);
}
