// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

#include <gneiss/engine/asset/loose_registry.hpp>

#include <filesystem>
#include <gneiss/engine/core/base/result.hpp>
#include <map>
#include <string>

namespace gneiss::tooling {

/** 为已存在的材质或纹理创建相邻的 .meta。成功返回新身份；目标已存在时保留原文件。 */
[[nodiscard]] result<guid, std::string> register_asset_source(const std::filesystem::path& source);

/** 一次扫描生成的身份到源文件映射，路径相对于传入目录。结果独立持有所有值。 */
struct asset_source {
  std::filesystem::path path;
  asset::loose_encoding encoding;
};
using asset_source_map = std::map<guid, asset_source>;
enum class source_selection { all, registered };
/** 读取单个作者文件已登记的身份，不创建 Sidecar。 */
[[nodiscard]] result<guid, std::string> read_asset_identity(const std::filesystem::path& source);

/** 扫描材质、纹理和相邻 Sidecar，遇到身份冲突、缺失或格式错误时返回诊断。 */
[[nodiscard]] result<asset_source_map, std::string>
scan_asset_sources(const std::filesystem::path& root,
                   source_selection selection = source_selection::all);

} // namespace gneiss::tooling
