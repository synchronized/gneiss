// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "media_import.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <map>
namespace gneiss::asset::tools {
namespace {
std::string_view token(std::string_view& text) {
  constexpr std::string_view space = " \t\r\n";
  text.remove_prefix(std::min(text.size(), text.find_first_not_of(space)));
  auto result = text.substr(0, text.find_first_of(space));
  text.remove_prefix(result.size());
  return result;
}
template <class T> bool number(std::string_view& text, T& value) {
  auto t = token(text);
  if (t.empty())
    return false;
  auto end = t.data() + t.size();
  auto r = std::from_chars(t.data(), end, value);
  return r.ec == std::errc{} && r.ptr == end;
}
void word(std::vector<std::byte>& dst, std::uint32_t v) {
  for (unsigned j = 0; j < 4; ++j)
    dst.push_back(std::byte((v >> (8 * j)) & 255));
}
}
outcome<imported<mesh>> import_obj(std::string_view text) {
  std::vector<std::byte> positions, indices;
  std::uint32_t vertices{}, max_index{};
  std::vector<std::byte> uv, combined;
  std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> corners;
  std::optional<bool> textured;
  imported<mesh> result;
  bool grouped = false;
  auto flush = [&] {
    if (indices.empty() ||
        (!result.chunks.empty() && indices.size() > result.chunks.back().bytes.view().size()))
      return false;
    result.chunks.push_back({semantic::indices, io::bytes::copy(indices)});
    indices.clear();
    return true;
  };
  while (!text.empty()) {
    auto line = text.substr(0, text.find('\n'));
    text.remove_prefix(line.size());
    if (!text.empty())
      text.remove_prefix(1);
    line = line.substr(0, line.find('#'));
    auto tag = token(line);
    if (tag.empty())
      continue;
    if (tag == "g") {
      if ((grouped && !flush()) || !indices.empty() || result.chunks.size() >= 15 ||
          token(line) != "lod" + std::to_string(result.chunks.size()))
        return caors::unexpected{problem::invalid_input};
      grouped = true;
    } else if (tag == "v") {
      for (int j = 0; j < 3; ++j) {
        float v{};
        if (!number(line, v) || !std::isfinite(v))
          return caors::unexpected{problem::invalid_input};
        word(positions, std::bit_cast<std::uint32_t>(v));
      }
      ++vertices;
    } else if (tag == "vt") {
      float u{}, v{};
      if (!number(line, u) || !number(line, v) || !std::isfinite(u) || !std::isfinite(v))
        return caors::unexpected{problem::invalid_input};
      word(uv, std::bit_cast<std::uint32_t>(u));
      word(uv, std::bit_cast<std::uint32_t>(1.f - v));
    } else if (tag == "f") {
      for (int j = 0; j < 3; ++j) {
        std::uint32_t index{};
        auto corner = token(line);
        auto split = corner.find('/');
        bool mapped = split != corner.npos;
        if (textured && *textured != mapped)
          return caors::unexpected{problem::invalid_input};
        textured = mapped;
        auto pos = corner.substr(0, split);
        if (!number(pos, index) || !index)
          return caors::unexpected{problem::invalid_input};
        max_index = std::max(index, max_index);
        if (!mapped) {
          word(indices, index - 1);
          continue;
        }
        auto coord = corner.substr(split + 1);
        std::uint32_t tex{};
        if (!number(coord, tex) || !tex || tex > uv.size() / 8 || index > vertices)
          return caors::unexpected{problem::invalid_input};
        // 顶点与 UV 独立编号。跨 LOD 共用同一张表，接缝两侧保留不同顶点。
        auto [it, inserted] =
            corners.try_emplace(std::pair{index, tex}, static_cast<std::uint32_t>(corners.size()));
        if (inserted) {
          auto xyz = positions.data() + 12ull * (index - 1);
          auto st = uv.data() + 8ull * (tex - 1);
          combined.insert(combined.end(), xyz, xyz + 12);
          combined.insert(combined.end(), st, st + 8);
        }
        word(indices, it->second);
      }
    } else
      return caors::unexpected{problem::invalid_input};
    if (!token(line).empty())
      return caors::unexpected{problem::invalid_input};
  }
  if (!max_index || max_index > vertices)
    return caors::unexpected{problem::invalid_input};
  if (!flush())
    return caors::unexpected{problem::invalid_input};
  if (!corners.empty()) {
    positions = std::move(combined);
    vertices = static_cast<std::uint32_t>(corners.size());
  }
  result.descriptor = {vertices,
                       static_cast<std::uint32_t>(result.chunks.front().bytes.view().size() / 4)};
  result.chunks.insert(
      result.chunks.begin(),
      logical_chunk{corners.empty() ? semantic::positions : semantic::positions_uv0,
                    io::bytes::copy(positions)});
  return result;
}
outcome<imported<texture>> import_ppm(std::string_view text) {
  std::uint32_t w{}, h{}, maxval{};
  if (token(text) != "P6" || !number(text, w) || !number(text, h) || !number(text, maxval) ||
      maxval != 255 || !w || !h || w > 4096 || h > 4096 || text.empty() ||
      text.find_first_of(" \r\n\t") != 0)
    return caors::unexpected{problem::invalid_input};
  text.remove_prefix(text.starts_with("\r\n") ? 2 : 1);
  if (text.size() != 3ull * w * h)
    return caors::unexpected{problem::invalid_input};
  std::vector<std::byte> pixels(w * h * 4, std::byte{255});
  for (std::size_t i = 0; i < text.size(); ++i)
    pixels[i / 3 * 4 + i % 3] = std::byte(static_cast<unsigned char>(text[i]));
  imported<texture> result{{w, h, 0}};
  for (;;) {
    result.chunks.push_back({semantic::rgba8, io::bytes::copy(pixels)});
    ++result.descriptor.levels;
    if (w == 1 && h == 1)
      break;
    auto nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
    std::vector<std::byte> next(nw * nh * 4, std::byte{255});
    // 按整数区间分配样本，奇数尺寸的末行和末列也参与平均。
    for (unsigned y = 0; y < nh; ++y)
      for (unsigned x = 0; x < nw; ++x)
        for (unsigned c = 0; c < 3; ++c) {
          unsigned sum{}, count{};
          for (unsigned j = y * h / nh; j < (y + 1) * h / nh; ++j)
            for (unsigned i = x * w / nw; i < (x + 1) * w / nw; ++i) {
              sum += std::to_integer<unsigned>(pixels[(j * w + i) * 4 + c]);
              ++count;
            }
          next[(y * nw + x) * 4 + c] = std::byte((sum + count / 2) / count);
        }
    pixels = std::move(next);
    w = nw;
    h = nh;
  }
  return result;
}
}
