// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <algorithm>
#include <gneiss/infrastructure/asset/manager.h>
#include <gneiss/resource/audio/clip.h>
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
}
