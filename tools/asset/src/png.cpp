// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "media_import.h"
#include <array>
#include <cstdlib>
#include <memory>

// 限制单次解压扩容，避免损坏的数据流绕过图像尺寸限制。
#define STBI_MALLOC(n) ((n) <= (128u << 20) ? std::malloc(n) : nullptr)
#define STBI_REALLOC_SIZED(p, old_size, n) ((n) <= (128u << 20) ? std::realloc(p, n) : nullptr)
#define STBI_FREE(p) std::free(p)
#define STBI_MAX_DIMENSIONS 4096
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

namespace gneiss::asset::tools {
namespace {
std::uint32_t big_endian(std::string_view data) {
  std::uint32_t value{};
  for (char byte : data.substr(0, 4))
    value = (value << 8) | static_cast<unsigned char>(byte);
  return value;
}
// stb 跳过 CRC，导入前先验证块边界和校验值，避免缓存损坏源。
bool valid_chunks(std::string_view data) {
  if (!data.starts_with("\x89PNG\r\n\x1a\n") || data.size() < 33 ||
      big_endian(data.substr(8)) != 13 || data.substr(12, 4) != "IHDR" || data[24] != 8)
    return false;
  data.remove_prefix(8);
  static constexpr auto table = [] {
    std::array<std::uint32_t, 256> values{};
    for (unsigned i = 0; i < 256; ++i) {
      auto crc = i;
      for (int bit = 0; bit < 8; ++bit)
        crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
      values[i] = crc;
    }
    return values;
  }();
  while (data.size() >= 12) {
    auto size = big_endian(data);
    if (size > data.size() - 12)
      return false;
    auto type = data.substr(4, 4);
    if (type == "acTL")
      return false;
    std::uint32_t crc = 0xffffffffu;
    for (char byte : data.substr(4, size + 4))
      crc = table[(crc ^ static_cast<unsigned char>(byte)) & 255] ^ (crc >> 8);
    if (~crc != big_endian(data.substr(8 + size)))
      return false;
    data.remove_prefix(12 + size);
    if (type == "IEND")
      return !size && data.empty();
  }
  return false;
}
}

outcome<rgba_image> decode_png(std::string_view data) {
  if (data.size() > (16u << 20) || !valid_chunks(data))
    return caors::unexpected{problem::invalid_input};
  int width{}, height{}, channels{};
  std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels{
      stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(data.data()),
                            static_cast<int>(data.size()), &width, &height, &channels,
                            STBI_rgb_alpha),
      stbi_image_free};
  if (!pixels)
    return caors::unexpected{problem::invalid_input};
  auto bytes = std::as_bytes(std::span{pixels.get(), 4ull * width * height});
  return rgba_image{static_cast<std::uint32_t>(width),
                    static_cast<std::uint32_t>(height),
                    {bytes.begin(), bytes.end()}};
}
}
