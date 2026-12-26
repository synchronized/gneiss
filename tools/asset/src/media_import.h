// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "writer.h"
namespace gneiss::asset::tools {
template <class T> struct imported {
  T descriptor{};
  std::vector<logical_chunk> chunks{};
};
outcome<imported<audio_clip>> import_wav(std::string_view data);
outcome<imported<mesh>> import_mesh(std::string_view data);
outcome<imported<mesh>> import_obj(std::string_view text);
// 导入器统一输出顶行在前的直通 RGBA8，后续构建阶段共享。
struct rgba_image {
  std::uint32_t width{}, height{};
  std::vector<std::byte> pixels;
};
outcome<rgba_image> decode_png(std::string_view data);
outcome<imported<texture>> import_texture(std::string_view text);
}
