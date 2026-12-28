// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <bit>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <cmath>
#include <gneiss/resource/media/media.h>
namespace gneiss {
namespace {
namespace ser = caors::serialization;
using namespace asset;
template <class T>
std::optional<T> restore(const reflection_generation& generation, std::span<const std::byte> bytes,
                         encoding format) {
  auto plan = generation.plan<T>();
  if (!plan || bytes.empty())
    return {};
  auto read = [&](ser::reader_node root) -> std::optional<T> {
    T value{};
    auto count = root.size();
    constexpr auto fields = std::is_same_v<T, shader_archive> ? 1u
                            : std::is_same_v<T, mesh>         ? 2u
                                                              : 3u;
    if (!count || *count != fields ||
        !plan->restore_into(caors::meta::make_any_ref(plan->root_type(), value), root))
      return {};
    return value;
  };
  if (format == encoding::json) {
    auto r = ser::json::open_reader(
        *plan, std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (r)
      return read((*r)->root());
  } else if (format == encoding::messagepack) {
    auto r = ser::messagepack::open_reader(*plan, bytes);
    if (r)
      return read((*r)->root());
  }
  return {};
}
bool words(std::span<const std::byte> data, std::uint32_t bound) {
  while (data.size() >= 4) {
    std::uint32_t v{};
    for (unsigned j = 0; j < 4; ++j)
      v |= std::to_integer<std::uint32_t>(data[j]) << (8 * j);
    if (bound ? v >= bound : !std::isfinite(std::bit_cast<float>(v)))
      return false;
    data = data.subspan(4);
  }
  return data.empty();
}
bool geometry(const mesh& m, std::span<stream_part> parts) {
  if (!m.vertices || !m.indices || m.indices % 3 || parts.size() < 2 ||
      !((parts[0].usage == semantic::positions && parts[0].decoded == 12ull * m.vertices) ||
        (parts[0].usage == semantic::positions_uv0 && parts[0].decoded == 20ull * m.vertices) ||
        (parts[0].usage == semantic::positions_uv0_normal &&
         parts[0].decoded == 32ull * m.vertices) ||
        (parts[0].usage == semantic::positions_uv0_normal_tangent &&
         parts[0].decoded == 48ull * m.vertices) ||
        (parts[0].usage == semantic::positions_uv0_uv1 && parts[0].decoded == 28ull * m.vertices) ||
        (parts[0].usage == semantic::positions_uv0_normal_uv1 &&
         parts[0].decoded == 40ull * m.vertices) ||
        (parts[0].usage == semantic::positions_uv0_normal_tangent_uv1 &&
         parts[0].decoded == 56ull * m.vertices)) ||
      parts[1].decoded < 4ull * m.indices)
    return false;
  parts[0].validate = words;
  if (parts[1].usage == semantic::section_indices) {
    // 单级网格的三角形索引之后，按材质槽顺序保存每段的结束位置。
    auto extra = parts[1].decoded - 4ull * m.indices;
    if (parts.size() != 2 || extra % 4 || extra < 8 || extra / 4 > m.indices / 3 || extra / 4 > 256)
      return false;
    parts[1].bound = m.vertices;
    parts[1].validate = [](std::span<const std::byte> data, std::uint32_t vertices) {
      if (data.size() < 12)
        return false;
      std::uint32_t count{};
      for (unsigned i = 0; i < 4; ++i)
        count |= std::to_integer<std::uint32_t>(data.last(4)[i]) << (8 * i);
      if (data.size() <= 4ull * count || !words(data.first(4ull * count), vertices))
        return false;
      auto ends = data.subspan(4ull * count);
      std::uint32_t previous{};
      while (ends.size() >= 4) {
        std::uint32_t end{};
        for (unsigned i = 0; i < 4; ++i)
          end |= std::to_integer<std::uint32_t>(ends[i]) << (8 * i);
        if (end <= previous || end % 3 || end > count)
          return false;
        previous = end;
        ends = ends.subspan(4);
      }
      return ends.empty() && previous == count;
    };
    return true;
  }
  if (parts[1].decoded != 4ull * m.indices)
    return false;
  auto previous = parts[1].decoded;
  for (auto& part : parts.subspan(1)) {
    if (part.usage != semantic::indices || !part.decoded || part.decoded % 12 ||
        part.decoded > previous)
      return false;
    part.validate = words;
    part.bound = m.vertices;
    previous = part.decoded;
  }
  return true;
}
bool library(const shader_archive& shader, std::span<stream_part> parts) {
  return shader.bytes && parts.size() == 1 && parts.front().usage == semantic::shader_library &&
         parts.front().decoded == shader.bytes;
}
bool samples(const audio_clip& clip, std::span<stream_part> parts) {
  if (!clip.frames || clip.frames > (8u << 20) || clip.channels < 1 || clip.channels > 2 ||
      clip.rate < 8000 || clip.rate > 192000)
    return false;
  auto left = clip.frames;
  for (auto& part : parts) {
    auto n = std::min(left, clip.block_frames());
    if (!n || part.usage != semantic::pcm_s16 || part.decoded != n * clip.channels * 2)
      return false;
    left -= n;
  }
  return !left;
}
bool pixels(const texture& t, std::span<stream_part> parts) {
  auto w = t.width, h = t.height;
  if (!w || !h || w > 4096 || h > 4096 || t.levels != parts.size() ||
      parts.size() != static_cast<std::size_t>(std::bit_width(std::max(w, h))))
    return false;
  for (auto& part : parts) {
    if (part.usage != semantic::rgba8 || part.decoded != 4ull * w * h)
      return false;
    w = std::max(1u, w / 2);
    h = std::max(1u, h / 2);
  }
  return true;
}
}
bool register_render_materials(caors::meta::registry_builder& types);
bool register_media(caors::meta::registry_builder& types) {
  return register_render_materials(types) &&
         !types
              .type<shader_archive>(
                  caors::stable_type_id::literal("259b1749-305d-4f63-b0c0-95f79766185b"))
              .property<&shader_archive::bytes>("bytes")(ser::field{.required = true})
              .capability<asset::loader>(
                  {asset::loader_ops::streamed<shader_archive, restore<shader_archive>, library>()})
              .metadata(ser::record{})
              .commit()
              .failed() &&
         !types
              .type<audio_clip>(
                  caors::stable_type_id::literal("63d49856-7485-4d9e-a6a7-8eb37bd89b2d"))
              .property<&audio_clip::rate>("rate")(ser::field{.required = true})
              .property<&audio_clip::channels>("channels")(ser::field{.required = true})
              .property<&audio_clip::frames>("frames")(ser::field{.required = true})
              .capability<asset::loader>(
                  {asset::loader_ops::streamed<audio_clip, restore<audio_clip>, samples>()})
              .metadata(ser::record{})
              .commit()
              .failed() &&
         !types.type<mesh>(caors::stable_type_id::literal("7b416a89-f3b9-4d00-a3db-4640082d6de3"))
              .property<&mesh::vertices>("vertices")(ser::field{.required = true})
              .property<&mesh::indices>("indices")(ser::field{.required = true})
              .capability<asset::loader>(
                  {asset::loader_ops::streamed<mesh, restore<mesh>, geometry>()})
              .metadata(ser::record{})
              .commit()
              .failed() &&
         !types
              .type<texture>(caors::stable_type_id::literal("c9a86c9c-1817-4014-bfad-7a7d321e907b"))
              .property<&texture::width>("width")(ser::field{.required = true})
              .property<&texture::height>("height")(ser::field{.required = true})
              .property<&texture::levels>("levels")(ser::field{.required = true})
              .capability<asset::loader>(
                  {asset::loader_ops::streamed<texture, restore<texture>, pixels>()})
              .metadata(ser::record{})
              .commit()
              .failed();
}
}
