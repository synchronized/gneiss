// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "infrastructure/io/native.hpp"
#include "infrastructure/vfs/vfs.hpp"
#include <filesystem>
namespace gneiss::vfs {
// 仅用于可信目录，允许系统解析符号链接。
mount_source directory(io::native_loop& loop, std::filesystem::path root, std::size_t limit);
}
