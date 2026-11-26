// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once

#include <gneiss/engine/core/meta/registry_fwd.hpp>
#include <gneiss/tooling/import/import_ir.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace gneiss::tooling {

struct write_report {
  bool success{};
  std::string diagnostic;
};

/** 使用宿主的冻结表写出材质、纹理及场景。失败保留原输出目录。 */
[[nodiscard]] write_report write_assets(const meta::registry_ref& registry, const import_ir& data,
                                        const std::filesystem::path& output_directory,
                                        std::string_view asset_uri_prefix = "asset://");

} // namespace gneiss::tooling
