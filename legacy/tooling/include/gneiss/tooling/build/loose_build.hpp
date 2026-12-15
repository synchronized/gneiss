// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <filesystem>
#include <gneiss/engine/asset/loose_registry.hpp>

namespace gneiss::tooling {
/** 从作者目录构建单块 loose 产物，最后原子替换 manifest.json。旧对象保留供已有 Reader 使用。
 * 返回已发布索引的位置；失败时现有 Manifest 保持有效。同目录并行成功时最后完成替换的构建生效。 */
[[nodiscard]] result<asset::loose_object, std::string>
build_loose_assets(const std::filesystem::path& source, const std::filesystem::path& output);
/** 构建工程中有 Sidecar 的资产。返回同一份已发布索引内指定材质的 GUID。 */
[[nodiscard]] result<guid, std::string>
build_project_material(const std::filesystem::path& root, const std::filesystem::path& relative);
}
