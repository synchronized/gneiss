// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "pipeline.h"
#include <caors/identity/guid.h>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace gneiss::asset::tools {
struct mapping {
  caors::guid asset;
  bool removed{};
  bool operator==(const mapping&) const = default;
};
struct program_pair {
  std::string vertex, fragment;
  bool material_only{};
  bool operator==(const program_pair&) const = default;
};
using program_settings = std::map<std::string, program_pair>;
// 材质提供的离线整数维度。逻辑值与预处理宏编码分别保存。
struct shader_feature {
  std::string name, macro;
  std::optional<std::uint32_t> fallback;
  std::map<std::uint32_t, std::uint32_t> domain;
  std::set<std::string> programs;
  bool operator==(const shader_feature&) const = default;
};
// 定位信息只对已确认的源文件版本有效，不参与资产身份生成。
struct source_location {
  std::string key, hint;
  bool operator==(const source_location&) const = default;
};
struct source_locations {
  std::string digest;
  std::map<std::string, source_location> keys;
  bool operator==(const source_locations&) const = default;
};
// 键为网格的源对象键，值按首次确认的逻辑槽序排列。
using slot_orders = std::map<std::string, std::vector<caors::guid>>;
struct identities {
  caors::guid source;
  std::uint64_t revision{};
  std::map<std::string, mapping> entries;
  program_settings programs{};
  std::map<caors::guid, shader_feature> features{};
  source_locations locations{};
  caors::guid pbr_template{};
  slot_orders slots{};
  bool operator==(const identities&) const = default;
};
// 仅接受提供方保证稳定的局部键。消失的键留墓碑，再出现须由上层显式处理。
[[nodiscard]] outcome<identities> reconcile(const identities& previous,
                                            std::span<const std::string> keys,
                                            source_locations locations = {},
                                            caors::guid pbr_template = {},
                                            const slot_orders& additions = {});
[[nodiscard]] std::optional<identities> parse_identities(std::string_view text);
[[nodiscard]] std::string encode_identities(const identities& value);
// 宿主须在单写者窗口内串行提交。恢复只接受与日志中旧、新内容之一精确匹配的现场。
[[nodiscard]] bool stage_identity(const std::filesystem::path& path, const identities& previous,
                                  const identities& candidate);
[[nodiscard]] bool recover_identity(const std::filesystem::path& path);
}
