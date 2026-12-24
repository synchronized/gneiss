// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <cstdint>

namespace gneiss {
/// 块 1 保存完整的离线程序库。渲染服务按当前后端解析，描述符不持有设备对象。
struct shader_archive {
  std::uint32_t bytes{};
};
/// 块 1 为位置、位置与 UV0 或位置与 UV0 及法线的交错数据。第 i 级索引在块 i+2，indices 为第 0
/// 级数量。
struct mesh {
  std::uint32_t vertices{}, indices{};
};
/// 第 mip 级 RGBA8 使用块号 mip+1。
struct texture {
  std::uint32_t width{}, height{}, levels{};
};
}
