// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <filesystem>
#include <gneiss/resource/scene/document.h>
namespace gneiss::asset::tools {
// 单写者。previous 为打开时读取的完整 JSON 字节，空串表示新建。文件系统错误沿用工具异常约定。
bool stage_document(const std::filesystem::path&, const std::string& previous,
                    const scene::author_document&);
bool recover_document(const std::filesystem::path&);
}
