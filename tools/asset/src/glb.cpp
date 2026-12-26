// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "media_import.h"
#include "publish.h"
#include <algorithm>
#include <bit>
#include <caors/serialization/json/value.h>
#include <cmath>
#include <memory>
#include <sstream>
#include <variant>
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

struct source_object {
  std::string locator, key;
  const char* name;
  std::string hint{};
  std::variant<imported<mesh>, imported<texture>> content{};
};

// 未声明 ID 时仅提供定位信息。损坏、重复或空的显式 ID 不允许降级。
outcome<std::vector<source_object>> objects(const cgltf_data& doc, std::size_t& bytes) {
  std::vector<source_object> result;
  auto add = [&](const auto& item, std::string kind, std::size_t index) {
    auto& row = result.emplace_back(kind + "." + std::to_string(index), "", item.name);
    auto& extras = item.extras;
    if (!extras.end_offset)
      return true;
    // cgltf 对 mesh 只记录 JSON 区间。
    if (!doc.json || extras.start_offset >= extras.end_offset || extras.end_offset > doc.json_size)
      return false;
    auto object = caors::serialization::json::parse(
        std::string_view(doc.json + extras.start_offset, extras.end_offset - extras.start_offset));
    if (!object)
      return false;
    auto* field = object->find_field("gneiss_id");
    if (!field)
      return true;
    auto* value = field->content.as_string();
    if (!value || value->size() != 36)
      return false;
    auto id = caors::guid::parse(std::string_view(value->data(), value->size()));
    if (!id || !*id)
      return false;
    row.key = "glb." + kind + "." + id->string();
    return true;
  };
  const auto invalid = caors::unexpected{problem::invalid_input};
  if (doc.meshes_count + doc.images_count > 4096)
    return invalid;
  for (std::size_t i = 0; i < doc.meshes_count; ++i)
    if (!add(doc.meshes[i], "mesh", i))
      return invalid;
  for (std::size_t i = 0; i < doc.images_count; ++i) {
    const auto& image = doc.images[i];
    if (!add(image, "image", i) || image.uri || !image.buffer_view || !image.mime_type ||
        std::string_view(image.mime_type) != "image/png")
      return invalid;
  }
  auto store = [&](std::size_t i, auto value) {
    auto& row = result[i];
    std::string hashes;
    for (auto& part : value.chunks) {
      bytes += part.bytes.view().size();
      if (bytes > (128u << 20))
        return false;
      if (row.key.empty())
        hashes += hex(*caors::sha256(part.bytes.view()));
    }
    // 仅供人对照的短摘要，绝不据此选择旧身份。
    if (row.key.empty())
      row.hint = hex(digest(hashes)).substr(0, 16);
    row.content = std::move(value);
    return true;
  };
  for (std::size_t i = 0; i < doc.meshes_count; ++i) {
    auto model = geometry(doc.meshes[i]);
    if (!model)
      return caors::unexpected{model.error()};
    if (!store(i, std::move(*model)))
      return caors::unexpected{problem::oversized};
  }
  for (std::size_t i = 0; i < doc.images_count; ++i) {
    auto view = doc.images[i].buffer_view;
    std::string_view png(reinterpret_cast<const char*>(cgltf_buffer_view_data(view)), view->size);
    if (!png.starts_with("\x89PNG"))
      return invalid;
    auto image = import_texture(png);
    if (!image)
      return caors::unexpected{image.error()};
    if (!store(doc.meshes_count + i, std::move(*image)))
      return caors::unexpected{problem::oversized};
  }
  return result;
}

std::string header(const identities& previous, const std::string& version) {
  return "GNMAP1 " + version + " " + hex(digest(encode_identities(previous)));
}

struct choices {
  std::map<std::string, std::string> assignments;
  std::set<std::string> removed;
};
std::optional<choices> read_choices(std::string_view text, const std::string& expected) {
  if (text.starts_with("\xef\xbb\xbf"))
    text.remove_prefix(3);
  std::istringstream input{std::string(text)};
  std::string line;
  if (!std::getline(input, line))
    return {};
  if (line.ends_with('\r'))
    line.pop_back();
  if (line != expected)
    return {};
  choices result;
  while (std::getline(input, line)) {
    std::istringstream fields(line);
    std::string locator, value, extra;
    if (!(fields >> locator) || locator.starts_with('#'))
      continue;
    if (!(fields >> value) || (fields >> extra))
      return {};
    if (locator == "remove") {
      if (!result.removed.insert(value).second)
        return {};
    } else if (!result.assignments.emplace(locator, value).second)
      return {};
  }
  return result;
}

outcome<identities> match_objects(const std::vector<source_object>& rows,
                                  const identities& previous, const std::string& version,
                                  std::optional<std::string_view> confirmation,
                                  std::vector<std::string>& keys) {
  const auto invalid = caors::unexpected{problem::invalid_input};
  choices selected;
  if (confirmation) {
    auto parsed = read_choices(*confirmation, header(previous, version));
    if (!parsed || !previous.source)
      return invalid;
    selected = std::move(*parsed);
  }
  std::map<std::string, std::string> old;
  for (auto& [key, row] : previous.entries)
    if (!row.removed)
      old.emplace(row.asset.string(), key);
  source_locations locations;
  for (auto& row : rows) {
    if (!row.key.empty()) {
      keys.push_back(row.key);
      continue;
    }
    auto prefix = row.locator.starts_with("mesh.") ? "glb.mesh.local." : "glb.image.local.";
    std::string key;
    if (previous.locations.digest == version) {
      auto it = previous.locations.keys.find(row.locator);
      if (it == previous.locations.keys.end())
        return invalid;
      key = it->second.key;
    } else {
      if (previous.source) {
        auto choice = selected.assignments.extract(row.locator);
        if (!choice)
          return invalid;
        if (choice.mapped() != "new") {
          auto found = old.find(choice.mapped());
          if (found == old.end())
            return invalid;
          key = found->second;
        }
      }
      if (key.empty()) {
        auto id = caors::guid::v4();
        if (!id)
          return caors::unexpected{problem::invalid_output};
        key = prefix + id->string();
      }
    }
    if (!key.starts_with(prefix))
      return invalid;
    locations.digest = version;
    locations.keys.emplace(row.locator,
                           source_location{key, previous.locations.digest == version
                                                    ? previous.locations.keys.at(row.locator).hint
                                                    : row.hint});
    keys.push_back(key);
  }
  if (!selected.assignments.empty())
    return invalid;
  auto next = reconcile(previous, keys, std::move(locations));
  if (!next)
    return caors::unexpected{next.error()};
  for (auto& [key, row] : previous.entries)
    if (!row.removed && next->entries.at(key).removed &&
        !selected.removed.erase(row.asset.string()))
      return invalid;
  if (!selected.removed.empty())
    return invalid;
  return next;
}
}

outcome<std::string> inspect_glb(const std::string& data, const identities& previous) {
  auto parsed = parse_glb(data);
  if (!parsed)
    return caors::unexpected{parsed.error()};
  auto bytes = data.size();
  auto rows = objects(**parsed, bytes);
  if (!rows)
    return caors::unexpected{rows.error()};
  auto version = hex(digest(data));
  auto text = header(previous, version) + "\n";
  std::map<std::string, std::string> locators;
  for (auto& [locator, location] : previous.locations.keys)
    locators.emplace(location.key, locator + " " + location.hint);
  for (auto& [key, row] : previous.entries)
    if (!row.removed)
      text += "# old " + (locators.contains(key) ? locators.at(key) : key) + " " +
              row.asset.string() + "\n";
  for (auto& row : *rows) {
    std::string_view name_view = row.name ? row.name : "";
    auto limit = std::min<std::size_t>(name_view.size(), 64);
    while (limit && limit < name_view.size() &&
           (static_cast<unsigned char>(name_view[limit]) & 0xc0) == 0x80)
      --limit;
    std::string name(name_view.substr(0, limit));
    for (auto& c : name)
      if (static_cast<unsigned char>(c) < 32)
        c = ' ';
    text += "# current " + row.locator + " " + (row.key.empty() ? row.hint : row.key) + " " + name +
            "\n";
    if (row.key.empty() && previous.locations.digest != version)
      text += row.locator + " ?\n";
  }
  return text;
}

outcome<imported<mesh>> import_mesh(std::string_view data) {
  if (!data.starts_with("glTF"))
    return import_obj(data);
  auto model = parse_glb(data);
  if (!model || (*model)->meshes_count != 1)
    return caors::unexpected{problem::invalid_input};
  return geometry((*model)->meshes[0]);
}
outcome<std::shared_ptr<const media_outputs>>
import_glb(const std::string& data, const identities& previous,
           std::optional<std::string_view> confirmation) {
  auto parsed = parse_glb(data);
  if (!parsed)
    return caors::unexpected{parsed.error()};
  const auto& doc = **parsed;
  auto bytes = data.size();
  auto rows = objects(doc, bytes);
  if (!rows)
    return caors::unexpected{rows.error()};
  std::vector<std::string> keys;
  auto source = digest(data);
  auto next = match_objects(*rows, previous, hex(source), confirmation, keys);
  if (!next)
    return caors::unexpected{next.error()};
  auto result = std::make_shared<media_outputs>();
  result->metadata = std::move(*next);
  result->source_digest = source;
  result->metadata_digest = digest(encode_identities(result->metadata));
  result->bytes = bytes;
  for (std::size_t i = 0; i < rows->size(); ++i) {
    auto asset = result->metadata.entries.at(keys[i]).asset;
    auto& content = (*rows)[i].content;
    if (auto* model = std::get_if<imported<mesh>>(&content))
      result->meshes.emplace(asset, std::move(*model));
    else
      result->images.emplace(asset, std::move(std::get<imported<texture>>(content)));
  }
  return std::shared_ptr<const media_outputs>(std::move(result));
}
}
