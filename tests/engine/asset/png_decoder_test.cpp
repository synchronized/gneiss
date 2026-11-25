// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "support/black_png.hpp"
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/function/asset/loaders/png_decoder.hpp>
#include <span>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <new>
#include <string>
#include <vector>

namespace {
enum class allocation_target { none, pixel_buffer, diagnostic_text };
thread_local allocation_target fail_allocations{};
thread_local std::size_t allocation_failures{};
}

// 针对 1×1 RGBA 像素与超出 SSO 的诊断文本持续拒绝分配。
// MSVC Debug 的字符串／vector 代理可在 noexcept 构造或移动中分配，
// 只注入这两个分配点并验证异常传播，保留代理分配与迭代器检查。
void* operator new(std::size_t size) {
  if ((fail_allocations == allocation_target::pixel_buffer && size == 4U) ||
      (fail_allocations == allocation_target::diagnostic_text && size >= 32U)) {
    ++allocation_failures;
    throw std::bad_alloc{};
  }
  if (auto* memory = std::malloc(size == 0U ? 1U : size)) {
    return memory;
  }
  throw std::bad_alloc{};
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, [[maybe_unused]] std::size_t size) noexcept {
  std::free(memory);
}

int main() {
  gneiss::install_fatal_handler();
  const auto& png = gneiss::tests::black_png;
  std::vector<std::byte> bytes;
  bytes.reserve(png.size());
  for (const auto value : png) {
    bytes.push_back(static_cast<std::byte>(value));
  }
  using namespace gneiss;
  auto image = decode_png(bytes);
  if (!image || image->width != 1U || image->height != 1U || image->pixels.size() != 4U)
    return 1;
  // 在 IHDR 后插入 intent=0 的 sRGB 块，解码保持相同的 RGBA8 样本。
  constexpr std::array<std::uint8_t, 13> srgb_chunk{0,   0, 0,    1,    's',  'R', 'G',
                                                    'B', 0, 0xae, 0xce, 0x1c, 0xe9};
  auto tagged = bytes;
  auto chunk = std::as_bytes(std::span{srgb_chunk});
  tagged.insert(tagged.begin() + 33, chunk.begin(), chunk.end());
  auto tagged_image = decode_png(tagged);
  if (image->has_srgb_chunk || !tagged_image || !tagged_image->has_srgb_chunk ||
      tagged_image->pixels != image->pixels)
    return 2;
  auto limited = decode_png(bytes, 3U);
  if (limited || limited.error().error != error::out_of_memory || limited.error().message.empty())
    return 3;
  auto exact = decode_png(bytes, 4U);
  if (!exact || exact->pixels.size() != 4U)
    return 4;
  allocation_failures = 0U;
  fail_allocations = allocation_target::pixel_buffer;
  bool pixel_threw = false;
  try {
    (void)decode_png(bytes);
  } catch (const std::bad_alloc&) {
    pixel_threw = true;
  }
  fail_allocations = allocation_target::none;
  if (!allocation_failures || !pixel_threw)
    return 5;
  const std::vector<std::byte> empty_bytes;
  allocation_failures = 0U;
  fail_allocations = allocation_target::diagnostic_text;
  bool diagnostic_threw = false;
  try {
    (void)decode_png(empty_bytes);
  } catch (const std::bad_alloc&) {
    diagnostic_threw = true;
  }
  fail_allocations = allocation_target::none;
  if (bool(allocation_failures) != diagnostic_threw)
    return 6;
  auto empty = decode_png(empty_bytes);
  if (empty || empty.error().error != error::invalid_argument || empty.error().message.empty())
    return 7;
  bytes.resize(16);
  auto truncated = decode_png(bytes);
  if (truncated || truncated.error().error != error::invalid_argument ||
      truncated.error().message.empty())
    return 2;
  return 0;
}
