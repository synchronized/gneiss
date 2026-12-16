// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "infrastructure/asset/manager.hpp"
#include "resource/media/media.hpp"
#include <algorithm>
#include <array>
#include <bitset>
namespace gneiss::asset {
// 仅在项目控制域的 World 任务中执行，项目须活到任务排空。返回值独立保活已验证的块。
// 从任意帧开始借用至多一个块内的完整帧。返回切片拥有预算，调用者按实际帧数推进独立游标。
inline chunk_task read_pcm(manager& assets, snapshot<audio_clip> clip, std::uint32_t first,
                           std::uint32_t limit) {
  if (!clip || !limit || first >= clip->frames)
    co_return caors::unexpected{error::bounds};
  auto size = clip->block_frames();
  auto offset = first % size;
  auto count = std::min({limit, size - offset, clip->frames - first});
  auto block = co_await assets.read_chunk_async(clip, first / size + 1);
  if (!block)
    co_return caors::unexpected{block.error()};
  auto stride = clip->channels * 2;
  co_return block->slice(offset * stride, count * stride);
}
struct texture_residency {
  snapshot<texture> version;
  std::uint32_t first;
  std::array<std::optional<chunk>, 16> levels{};
  std::optional<error> failure{};
};
struct mesh_residency {
  snapshot<mesh> version;
  chunk positions;
  std::array<std::optional<chunk>, 15> indices{};
  std::array<std::optional<error>, 15> failures{};
  [[nodiscard]] std::optional<std::size_t> select(std::size_t desired) const {
    for (auto i = desired; i < indices.size(); ++i)
      if (indices[i])
        return i;
    return {};
  }
};
inline bool terminal(error reason) { return reason == error::closed || reason == error::cancelled; }
// 先固定最小 mip，只向更精细的方向连续扩展。尾级失败时没有可用结果。
inline caors::task<result<texture_residency>> load_mips(manager& assets, snapshot<texture> version,
                                                        std::uint32_t first) {
  if (!version || first >= version->levels)
    co_return caors::unexpected{error::bounds};
  texture_residency out{version, version->levels};
  while (out.first > first) {
    auto block = co_await assets.read_chunk_async(version, out.first);
    if (!block) {
      if (terminal(block.error()) || out.first == version->levels)
        co_return caors::unexpected{block.error()};
      out.failure = block.error();
      break;
    }
    out.levels[--out.first] = std::move(*block);
  }
  co_return std::move(out);
}
// 共享位置，优先保证最粗索引。其他级允许缺口，回退只选择更粗的可用级。
inline caors::task<result<mesh_residency>> load_lods(manager& assets, snapshot<mesh> version,
                                                     std::bitset<15> desired) {
  if (version.chunk_count() < 2)
    co_return caors::unexpected{error::invalid};
  auto count = version.chunk_count() - 1;
  if ((desired >> count).any())
    co_return caors::unexpected{error::bounds};
  auto positions = co_await assets.read_chunk_async(version, 1);
  if (!positions)
    co_return caors::unexpected{positions.error()};
  mesh_residency out{version, std::move(*positions)};
  for (auto i = count; i > 0; --i) {
    if (i != count && !desired[i - 1])
      continue;
    auto block = co_await assets.read_chunk_async(version, i + 1);
    if (!block) {
      if (i == count || terminal(block.error()))
        co_return caors::unexpected{block.error()};
      out.failures[i - 1] = block.error();
    } else
      out.indices[i - 1] = std::move(*block);
  }
  co_return std::move(out);
}
}
