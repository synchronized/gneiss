// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "media_import.hpp"
#include <algorithm>
#include <bit>
#include <miniaudio.h>

namespace gneiss::asset::tools {
namespace {
// 先检查 RIFF 声明边界，避免宽容解码器把截断输入当成较短的资产。
std::uint32_t le(std::string_view data, std::size_t offset, unsigned width = 4) {
  std::uint32_t v{};
  for (unsigned i = 0; i < width; ++i)
    v |= std::uint32_t{static_cast<unsigned char>(data[offset + i])} << (8 * i);
  return v;
}
std::optional<audio_clip> inspect(std::string_view data) {
  if (data.size() < 12 || data.size() > (16u << 20) || !data.starts_with("RIFF") ||
      le(data, 4) != data.size() - 8 || data.substr(8, 4) != "WAVE")
    return {};
  data.remove_prefix(12);
  audio_clip clip{};
  std::uint32_t stride{};
  while (!data.empty()) {
    if (data.size() < 8)
      return {};
    auto tag = data.substr(0, 4);
    auto size = le(data, 4);
    data.remove_prefix(8);
    if (size > data.size() || size + (size & 1u) > data.size())
      return {};
    if (tag == "fmt ") {
      if (stride || size < 16 || le(data, 0, 2) != 1)
        return {};
      clip.channels = le(data, 2, 2);
      clip.rate = le(data, 4);
      auto bits = le(data, 14, 2);
      if (!clip.channels || clip.channels > 2 || clip.rate < 8000 || clip.rate > 192000 ||
          (bits != 16 && bits != 24))
        return {};
      stride = clip.channels * (bits / 8);
      if (le(data, 12, 2) != stride || le(data, 8) != stride * clip.rate)
        return {};
    } else if (tag == "data") {
      if (!stride || clip.frames || !size || size % stride)
        return {};
      clip.frames = size / stride;
    }
    data.remove_prefix(size + (size & 1u));
  }
  if (!clip.frames)
    return {};
  return clip;
}
}
outcome<imported<audio_clip>> import_wav(std::string_view data) {
  auto clip = inspect(data);
  if (!clip)
    return caors::unexpected{problem::invalid_input};
  auto config = ma_decoder_config_init(ma_format_s16, 0, 0);
  config.encodingFormat = ma_encoding_format_wav;
  ma_decoder decoder{};
  if (ma_decoder_init_memory(data.data(), data.size(), &config, &decoder) != MA_SUCCESS)
    return caors::unexpected{problem::invalid_input};
  std::unique_ptr<ma_decoder, decltype(&ma_decoder_uninit)> guard{&decoder, ma_decoder_uninit};
  ma_uint64 frames{};
  if (decoder.outputChannels != clip->channels || decoder.outputSampleRate != clip->rate ||
      ma_decoder_get_length_in_pcm_frames(&decoder, &frames) != MA_SUCCESS ||
      frames != clip->frames)
    return caors::unexpected{problem::invalid_input};
  imported<audio_clip> output{*clip};
  std::vector<ma_int16> pcm(std::min(clip->frames, clip->block_frames()) * clip->channels);
  for (auto left = clip->frames; left;) {
    auto n = std::min(left, clip->block_frames());
    ma_uint64 read{};
    if (ma_decoder_read_pcm_frames(&decoder, pcm.data(), n, &read) != MA_SUCCESS || read != n)
      return caors::unexpected{problem::invalid_input};
    auto bytes = std::as_writable_bytes(std::span{pcm}.first(n * clip->channels));
    if constexpr (std::endian::native == std::endian::big)
      for (std::size_t i = 0; i < bytes.size(); i += 2)
        std::swap(bytes[i], bytes[i + 1]);
    output.chunks.push_back({semantic::pcm_s16, io::bytes::copy(bytes)});
    left -= n;
  }
  return output;
}
}
