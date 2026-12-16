// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "writer.hpp"
namespace gneiss::asset::tools {
template <class T> struct imported {
  T descriptor{};
  std::vector<logical_chunk> chunks{};
};
outcome<imported<audio_clip>> import_wav(std::string_view data);
outcome<imported<mesh>> import_obj(std::string_view text);
outcome<imported<texture>> import_ppm(std::string_view text);
}
