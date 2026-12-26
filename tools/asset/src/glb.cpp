// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "media_import.h"
#include "publish.h"
#include <bit>
#include <caors/serialization/json/value.h>
#include <cmath>
#include <memory>
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

namespace gneiss::asset::tools {
namespace {
void append(std::vector<std::byte>& bytes, std::uint32_t value) {
  for (unsigned i = 0; i < 4; ++i)
    bytes.push_back(std::byte((value >> (i * 8)) & 255));
}

// 只读取内嵌 BIN。先以除法核对步长和计数，再交给 cgltf 访问元素。
bool valid_storage(const cgltf_data& model) {
  if (model.buffers_count != 1 || model.buffers[0].uri || !model.bin ||
      model.buffers[0].size > model.bin_size || model.extensions_required_count ||
      !model.meshes_count || model.skins_count || model.animations_count)
    return false;
  for (std::size_t i = 0; i < model.buffer_views_count; ++i) {
    auto& view = model.buffer_views[i];
    if (view.has_meshopt_compression || view.offset > model.buffers[0].size ||
        view.size > model.buffers[0].size - view.offset)
      return false;
  }
  for (std::size_t i = 0; i < model.accessors_count; ++i) {
    auto& a = model.accessors[i];
    auto* v = a.buffer_view;
    auto width = cgltf_calc_size(a.type, a.component_type);
    auto unit = cgltf_component_size(a.component_type);
    if (!v || a.is_sparse || !a.count || !unit || !width || a.stride < width ||
        a.offset > v->size || width > v->size - a.offset || (v->offset + a.offset) % unit ||
        a.stride % unit || a.count - 1 > (v->size - a.offset - width) / a.stride)
      return false;
  }
  return true;
}
bool attribute(const cgltf_accessor* a, cgltf_type type) {
  return a && a->type == type && a->component_type == cgltf_component_type_r_32f && !a->normalized;
}
using document = std::unique_ptr<cgltf_data, decltype(&cgltf_free)>;
outcome<document> parse_glb(std::string_view data) {
  const auto invalid = caors::unexpected{problem::invalid_input};
  if (data.size() < 28 || data.size() > (16u << 20))
    return invalid;
  std::uint32_t length{};
  for (unsigned i = 0; i < 4; ++i)
    length |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[8 + i])) << (8 * i);
  if (length != data.size())
    return invalid;
  cgltf_options options{};
  options.type = cgltf_file_type_glb;
  cgltf_data* raw{};
  if (cgltf_parse(&options, data.data(), data.size(), &raw) != cgltf_result_success)
    return invalid;
  std::unique_ptr<cgltf_data, decltype(&cgltf_free)> model(raw, cgltf_free);
  if (!valid_storage(*model) ||
      cgltf_load_buffers(&options, raw, nullptr) != cgltf_result_success ||
      cgltf_validate(raw) != cgltf_result_success)
    return invalid;
  return model;
}
outcome<imported<mesh>> geometry(const cgltf_mesh& source) {
  const auto invalid = caors::unexpected{problem::invalid_input};
  if (!source.primitives_count || source.primitives_count > 256)
    return invalid;
  std::vector<std::byte> vertices, indices;
  std::vector<std::uint32_t> ends;
  std::uint32_t base{}, stride{};
  semantic usage{};
  for (std::size_t part = 0; part < source.primitives_count; ++part) {
    const auto& prim = source.primitives[part];
    // 一个图元对应一个槽，材质由场景指定。源文件的材质索引不充当资产身份。
    if (prim.type != cgltf_primitive_type_triangles || prim.targets_count ||
        prim.has_draco_mesh_compression)
      return invalid;
    auto get = [&](cgltf_attribute_type type) { return cgltf_find_accessor(&prim, type, 0); };
    auto pos = get(cgltf_attribute_type_position);
    auto uv = get(cgltf_attribute_type_texcoord);
    auto normal = get(cgltf_attribute_type_normal);
    auto tangent = get(cgltf_attribute_type_tangent);
    if (!attribute(pos, cgltf_type_vec3) || (uv && !attribute(uv, cgltf_type_vec2)) ||
        (normal && (!uv || !attribute(normal, cgltf_type_vec3))) ||
        (tangent && (!normal || !attribute(tangent, cgltf_type_vec4))) ||
        prim.attributes_count != 1u + bool(uv) + bool(normal) + bool(tangent))
      return invalid;
    auto width = tangent ? 48u : normal ? 32u : uv ? 20u : 12u;
    if (stride && stride != width)
      return invalid;
    stride = width;
    usage = tangent  ? semantic::positions_uv0_normal_tangent
            : normal ? semantic::positions_uv0_normal
            : uv     ? semantic::positions_uv0
                     : semantic::positions;
    auto idx = prim.indices;
    auto count = idx ? idx->count : pos->count;
    if (!count || count % 3 ||
        (idx && (idx->type != cgltf_type_scalar || idx->normalized ||
                 idx->stride != cgltf_component_size(idx->component_type))) ||
        count > (64u << 20) / 4 || pos->count > (64u << 20) / width ||
        vertices.size() + indices.size() + pos->count * width + count * 4 > (64u << 20))
      return invalid;
    for (std::size_t i = 0; i < pos->count; ++i) {
      float axis[3]{};
      for (auto a : {pos, uv, normal, tangent}) {
        if (!a)
          continue;
        float values[4]{};
        auto n = cgltf_num_components(a->type);
        if (a->count != pos->count || !cgltf_accessor_read_float(a, i, values, n))
          return invalid;
        if ((a == normal || a == tangent) &&
            std::abs(std::hypot(values[0], values[1], values[2]) - 1.f) > 0.001f)
          return invalid;
        if (a == normal)
          for (int j = 0; j < 3; ++j)
            axis[j] = values[j];
        if (a == tangent) {
          const auto alignment = axis[0] * values[0] + axis[1] * values[1] + axis[2] * values[2];
          if (std::abs(values[3]) != 1.f || std::abs(alignment) > 0.001f)
            return invalid;
        }
        for (std::size_t j = 0; j < n; ++j) {
          if (!std::isfinite(values[j]))
            return invalid;
          append(vertices, std::bit_cast<std::uint32_t>(values[j]));
        }
      }
    }
    for (std::size_t i = 0; i < count; ++i) {
      auto index = idx ? cgltf_accessor_read_index(idx, i) : i;
      if (index >= pos->count)
        return invalid;
      append(indices, base + static_cast<std::uint32_t>(index));
    }
    base += static_cast<std::uint32_t>(pos->count);
    ends.push_back(static_cast<std::uint32_t>(indices.size() / 4));
  }
  imported<mesh> out{{base, ends.back()}};
  if (ends.size() > 1)
    for (auto end : ends)
      append(indices, end);
  out.chunks.push_back({usage, io::bytes::copy(vertices)});
  out.chunks.push_back(
      {ends.size() > 1 ? semantic::section_indices : semantic::indices, io::bytes::copy(indices)});
  return out;
}

// 只接受导出方显式提供的稳定标识。名称、索引、内容和数组顺序均不参与匹配。
std::optional<std::string> object_key(const cgltf_data& doc, const cgltf_extras& extras,
                                      std::string_view prefix) {
  // cgltf 1.15 对 mesh 只记录 JSON 区间。两类对象统一读取原始区间。
  if (!doc.json || extras.start_offset >= extras.end_offset || extras.end_offset > doc.json_size)
    return {};
  std::string_view text(doc.json + extras.start_offset, extras.end_offset - extras.start_offset);
  auto object = caors::serialization::json::parse(text);
  auto* field = object ? object->find_field("gneiss_id") : nullptr;
  auto* value = field ? field->content.as_string() : nullptr;
  if (!value || value->size() != 36)
    return {};
  auto id = caors::guid::parse(std::string_view(value->data(), value->size()));
  if (!id || !*id)
    return {};
  return std::string(prefix) + id->string();
}
}

outcome<imported<mesh>> import_mesh(std::string_view data) {
  if (!data.starts_with("glTF"))
    return import_obj(data);
  auto model = parse_glb(data);
  if (!model || (*model)->meshes_count != 1)
    return caors::unexpected{problem::invalid_input};
  return geometry((*model)->meshes[0]);
}
outcome<std::shared_ptr<const media_outputs>> import_glb(const std::string& data,
                                                         const identities& previous) {
  auto parsed = parse_glb(data);
  const auto invalid = caors::unexpected{problem::invalid_input};
  if (!parsed)
    return invalid;
  const auto& doc = **parsed;
  if (doc.meshes_count + doc.images_count > 4096)
    return invalid;
  std::vector<std::string> keys;
  for (std::size_t i = 0; i < doc.meshes_count; ++i) {
    auto key = object_key(doc, doc.meshes[i].extras, "glb.mesh.");
    if (!key)
      return invalid;
    keys.push_back(*key);
  }
  for (std::size_t i = 0; i < doc.images_count; ++i) {
    const auto& image = doc.images[i];
    auto key = object_key(doc, image.extras, "glb.image.");
    if (!key || image.uri || !image.buffer_view || !image.mime_type ||
        std::string_view(image.mime_type) != "image/png")
      return invalid;
    keys.push_back(*key);
  }
  auto next = reconcile(previous, keys);
  if (!next)
    return caors::unexpected{next.error()};
  auto result = std::make_shared<media_outputs>();
  result->metadata = std::move(*next);
  result->source_digest = digest(data);
  result->metadata_digest = digest(encode_identities(result->metadata));
  result->bytes = data.size();
  auto add = [&](auto& outputs, std::size_t i, auto value) {
    for (auto& part : value.chunks)
      result->bytes += part.bytes.view().size();
    outputs.emplace(result->metadata.entries.at(keys[i]).asset, std::move(value));
    return result->bytes <= (128u << 20);
  };
  for (std::size_t i = 0; i < doc.meshes_count; ++i) {
    auto model = geometry(doc.meshes[i]);
    if (!model)
      return caors::unexpected{model.error()};
    if (!add(result->meshes, i, std::move(*model)))
      return caors::unexpected{problem::oversized};
  }
  for (std::size_t i = 0; i < doc.images_count; ++i) {
    auto view = doc.images[i].buffer_view;
    std::string_view bytes(reinterpret_cast<const char*>(cgltf_buffer_view_data(view)), view->size);
    if (!bytes.starts_with("\x89PNG"))
      return invalid;
    auto image = import_texture(bytes);
    if (!image)
      return caors::unexpected{image.error()};
    if (!add(result->images, doc.meshes_count + i, std::move(*image)))
      return caors::unexpected{problem::oversized};
  }
  return std::shared_ptr<const media_outputs>(std::move(result));
}
}
