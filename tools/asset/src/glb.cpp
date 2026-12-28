// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "media_import.h"
#include "publish.h"
#include <algorithm>
#include <bit>
#include <caors/integration/math_type_declaration.h>
#include <caors/serialization/json/value.h>
#include <cmath>
#include <gneiss/resource/media/mesh_renderer_description.h>
#include <gneiss/resource/scene/document.h>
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
      model.buffers[0].size > model.bin_size || !model.meshes_count || model.skins_count ||
      model.animations_count)
    return false;
  for (std::size_t i = 0; i < model.extensions_required_count; ++i)
    if (std::string_view{model.extensions_required[i]} != "KHR_texture_transform")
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
    auto uv1 = cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, 1);
    auto normal = get(cgltf_attribute_type_normal);
    auto tangent = get(cgltf_attribute_type_tangent);
    if (!attribute(pos, cgltf_type_vec3) || (uv && !attribute(uv, cgltf_type_vec2)) ||
        (uv1 && (!uv || !attribute(uv1, cgltf_type_vec2))) ||
        (normal && (!uv || !attribute(normal, cgltf_type_vec3))) ||
        (tangent && (!normal || !attribute(tangent, cgltf_type_vec4))) ||
        prim.attributes_count != 1u + bool(uv) + bool(uv1) + bool(normal) + bool(tangent))
      return invalid;
    auto width = (tangent ? 48u : normal ? 32u : uv ? 20u : 12u) + (uv1 ? 8u : 0u);
    if (stride && stride != width)
      return invalid;
    stride = width;
    usage = uv1       ? (tangent  ? semantic::positions_uv0_normal_tangent_uv1
                         : normal ? semantic::positions_uv0_normal_uv1
                                  : semantic::positions_uv0_uv1)
            : tangent ? semantic::positions_uv0_normal_tangent
            : normal  ? semantic::positions_uv0_normal
            : uv      ? semantic::positions_uv0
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
      for (auto a : {pos, uv, normal, tangent, uv1}) {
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

// 标准表面约定由项目模板选择。离线工具只使用参数 GUID，无需 Granit 设备或运行库。
struct pbr_source {
  material instance;
  std::map<caors::guid, std::size_t> images;
};
std::optional<pbr_source> read_surface(const cgltf_data& doc, const cgltf_material& source,
                                       caors::guid base, std::string& hint) {
  using id = caors::guid;
  const auto& pbr = source.pbr_metallic_roughness;
  auto unit = [](float v) { return v >= 0 && v <= 1; };
  if (source.unlit || source.has_pbr_specular_glossiness || source.has_clearcoat ||
      source.has_transmission || source.has_volume || source.has_ior || source.has_specular ||
      source.has_sheen || source.has_emissive_strength || source.has_iridescence ||
      source.has_diffuse_transmission || source.has_anisotropy || source.has_dispersion ||
      source.extensions_count || !std::ranges::all_of(pbr.base_color_factor, unit) ||
      !std::ranges::all_of(source.emissive_factor, unit) || !unit(pbr.metallic_factor) ||
      !unit(pbr.roughness_factor))
    return {};
  auto strength = source.occlusion_texture.texture ? source.occlusion_texture.scale : 1.f;
  auto normal = source.normal_texture.texture ? source.normal_texture.scale : 1.f;
  if (!unit(strength) || !std::isfinite(normal))
    return {};
  pbr_source result;
  result.instance.base = ref<material_template>{base};
  result.instance.sides =
      source.double_sided ? surface_sides::double_sided : surface_sides::single_sided;
  switch (source.alpha_mode) {
  case cgltf_alpha_mode_opaque:
    break;
  case cgltf_alpha_mode_mask:
    if (!unit(source.alpha_cutoff))
      return {};
    result.instance.alpha = surface_alpha::mask;
    break;
  case cgltf_alpha_mode_blend:
    result.instance.alpha = surface_alpha::blend;
    break;
  default:
    return {};
  }
  auto& values = result.instance.overrides;
  auto* color = pbr.base_color_factor;
  auto* emission = source.emissive_factor;
  std::vector<std::byte> evidence;
  append(evidence, static_cast<std::uint32_t>(result.instance.alpha));
  if (source.double_sided)
    append(evidence, 2u);
  auto constant = [&](id parameter, caors::vec4 v) {
    values.emplace(parameter, v);
    for (int i = 0; i < 4; ++i)
      append(evidence, std::bit_cast<std::uint32_t>(v[i]));
  };
  constant(id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa01"),
           {color[0], color[1], color[2],
            result.instance.alpha == surface_alpha::opaque ? 1.f : color[3]});
  constant(id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa02"),
           {emission[0], emission[1], emission[2], pbr.metallic_factor});
  constant(id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa03"),
           {pbr.roughness_factor, strength, normal,
            result.instance.alpha == surface_alpha::mask ? source.alpha_cutoff : 0.f});
  auto bind = [&](const cgltf_texture_view& view, id image, id sampler) {
    if (!view.texture) {
      append(evidence, 0);
      return true;
    }
    const auto& map = *view.texture;
    const auto* s = map.sampler;
    texture_uv uv;
    const auto& transform = view.transform;
    const auto set =
        view.has_transform && transform.has_texcoord ? transform.texcoord : view.texcoord;
    if (set < 0 || set > 1)
      return false;
    uv.set = static_cast<std::uint32_t>(set);
    if (view.has_transform) {
      uv.offset = {transform.offset[0], transform.offset[1]};
      uv.scale = {transform.scale[0], transform.scale[1]};
      uv.rotation = transform.rotation;
    }
    if (uv != texture_uv{}) {
      if (&view == &source.normal_texture &&
          (uv.set || uv.rotation != 0 || uv.scale.x <= 0 || uv.scale.y <= 0))
        return false;
      result.instance.coordinates.emplace(image, uv);
      append(evidence, uv.set);
      for (float v : {uv.offset.x, uv.offset.y, uv.scale.x, uv.scale.y, uv.rotation}) {
        if (!std::isfinite(v))
          return false;
        append(evidence, std::bit_cast<std::uint32_t>(v));
      }
    }
    if (!map.image || map.has_basisu || map.has_webp || map.extensions_count)
      return false;
    auto address = [](cgltf_wrap_mode mode) {
      switch (mode) {
      case cgltf_wrap_mode_clamp_to_edge:
        return sampler_address::clamp_to_edge;
      case cgltf_wrap_mode_repeat:
        return sampler_address::repeat;
      case cgltf_wrap_mode_mirrored_repeat:
        return sampler_address::mirror_repeat;
      default:
        return sampler_address{};
      }
    };
    // glTF 省略采样器时两轴重复，未指定过滤时选择三线性。
    auto desc = sampler_desc::uniform(sampler_filter::linear);
    desc.address_u = s ? address(s->wrap_s) : sampler_address::repeat;
    desc.address_v = s ? address(s->wrap_t) : sampler_address::repeat;
    if (s) {
      if (s->mag_filter == cgltf_filter_type_nearest)
        desc.mag_filter = sampler_filter::nearest;
      else if (s->mag_filter != cgltf_filter_type_linear &&
               s->mag_filter != cgltf_filter_type_undefined)
        return false;
      switch (s->min_filter) {
      case cgltf_filter_type_nearest_mipmap_nearest:
        desc.min_filter = desc.mip_filter = sampler_filter::nearest;
        break;
      case cgltf_filter_type_linear_mipmap_nearest:
        desc.mip_filter = sampler_filter::nearest;
        break;
      case cgltf_filter_type_nearest_mipmap_linear:
        desc.min_filter = sampler_filter::nearest;
        break;
      case cgltf_filter_type_linear_mipmap_linear:
      case cgltf_filter_type_undefined:
        break;
      case cgltf_filter_type_nearest:
      case cgltf_filter_type_linear:
        desc.base_level_only = true;
        desc.mip_filter = sampler_filter::nearest;
        desc.min_filter = s->min_filter == cgltf_filter_type_nearest ? sampler_filter::nearest
                                                                     : sampler_filter::linear;
        break;
      default:
        return false;
      }
    }
    if (!desc.valid())
      return false;
    auto index = cgltf_image_index(&doc, map.image);
    result.images.emplace(image, index);
    values.emplace(sampler, desc);
    append(evidence, static_cast<std::uint32_t>(index + 1));
    for (auto filter : {desc.min_filter, desc.mag_filter, desc.mip_filter})
      append(evidence, static_cast<std::uint32_t>(filter));
    append(evidence, static_cast<std::uint32_t>(desc.address_u));
    append(evidence, static_cast<std::uint32_t>(desc.address_v));
    if (desc.base_level_only)
      append(evidence, 9728u);
    return true;
  };
  if (!bind(pbr.base_color_texture, id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa10"),
            id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa11")) ||
      !bind(pbr.metallic_roughness_texture, id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa12"),
            id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa13")) ||
      !bind(source.normal_texture, id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa14"),
            id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa15")) ||
      !bind(source.occlusion_texture, id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa16"),
            id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa17")) ||
      !bind(source.emissive_texture, id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa18"),
            id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa19")))
    return {};
  hint = hex(*caors::sha256(evidence)).substr(0, 16);
  return result;
}

// 缺失字段返回空 GUID，显式但无效的字段拒绝导入。
std::optional<caors::guid> stable_id(const cgltf_data& doc, const cgltf_extras& extras,
                                     const char* key) {
  if (!extras.end_offset)
    return caors::guid{};
  if (!doc.json || extras.start_offset >= extras.end_offset || extras.end_offset > doc.json_size)
    return {};
  auto object = caors::serialization::json::parse(
      std::string_view(doc.json + extras.start_offset, extras.end_offset - extras.start_offset));
  if (!object)
    return {};
  auto* field = object->find_field(key);
  if (!field)
    return caors::guid{};
  auto* value = field->content.as_string();
  if (!value || value->size() != 36)
    return {};
  auto id = caors::guid::parse(std::string_view(value->data(), value->size()));
  if (!id || !*id)
    return {};
  return *id;
}

struct source_object {
  std::string locator, key;
  const char* name;
  std::string hint{};
  std::vector<caors::guid> slots{};
  std::variant<imported<mesh>, imported<texture>, pbr_source> content{};
};

// 未声明 ID 时仅提供定位信息。损坏、重复或空的显式 ID 不允许降级。
outcome<std::vector<source_object>> objects(const cgltf_data& doc, std::size_t& bytes,
                                            caors::guid base, std::string* detail) {
  std::vector<source_object> result;
  auto add = [&](const auto& item, std::string kind, std::size_t index) {
    auto& row = result.emplace_back(kind + "." + std::to_string(index), "", item.name);
    auto id = stable_id(doc, item.extras, "gneiss_id");
    if (!id)
      return false;
    if (!*id)
      return true;
    row.key = "glb." + kind + "." + id->string();
    return true;
  };
  const auto invalid = caors::unexpected{problem::invalid_input};
  if (doc.meshes_count + doc.images_count + (base ? doc.materials_count : 0) > 4096)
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
    const auto& mesh = doc.meshes[i];
    auto& slots = result[i].slots;
    std::set<caors::guid> unique;
    for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
      auto id = stable_id(doc, mesh.primitives[j].extras, "gneiss_slot_id");
      if (!id || (*id && !unique.insert(*id).second)) {
        if (detail)
          *detail = result[i].locator + " 图元 " + std::to_string(j) +
                    (id ? " 重复的 gneiss_slot_id " + id->string() : " 无效的 gneiss_slot_id");
        return invalid;
      }
      if (*id)
        slots.push_back(*id);
    }
    if (!slots.empty() && slots.size() != mesh.primitives_count) {
      if (detail)
        *detail = result[i].locator + " 仅有 " + std::to_string(slots.size()) + "/" +
                  std::to_string(mesh.primitives_count) + " 个图元提供了 gneiss_slot_id";
      return invalid;
    }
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
  if (base) {
    for (std::size_t i = 0; i < doc.materials_count; ++i) {
      if (!add(doc.materials[i], "material", i))
        return invalid;
      auto surface = read_surface(doc, doc.materials[i], base, result.back().hint);
      if (!surface)
        return invalid;
      result.back().content = std::move(*surface);
    }
    for (std::size_t i = 0; i < doc.meshes_count; ++i) {
      const auto& mesh = doc.meshes[i];
      for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
        const auto& prim = mesh.primitives[j];
        if (!prim.material)
          continue;
        const auto index =
            doc.meshes_count + doc.images_count + cgltf_material_index(&doc, prim.material);
        const auto& surface = std::get<pbr_source>(result[index].content);
        // 默认 UV0 不写入坐标覆盖，但所有使用贴图的布局都需要它。
        if (!surface.images.empty() &&
            !cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, 0))
          return invalid;
        for (const auto& [_, uv] : surface.instance.coordinates)
          if (!cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, uv.set))
            return invalid;
      }
    }
    for (std::size_t i = 0; i < doc.scenes_count; ++i) {
      auto id = stable_id(doc, doc.scenes[i].extras, "gneiss_prefab_id");
      if (!id)
        return invalid;
      if (*id) {
        if (doc.scenes_count != 1 || doc.scenes[i].nodes_count != 1 || !doc.nodes_count ||
            doc.nodes_count > 4096)
          return invalid;
        result.emplace_back("prefab.0", "glb.prefab." + id->string(), doc.scenes[i].name);
      }
    }
  }
  return result;
}

std::string header(const identities& previous, const std::string& version, caors::guid base) {
  return "GNMAP1 " + version + " " + hex(digest(encode_identities(previous))) +
         (base ? " " + base.string() : "");
}

// 单场景、显式源身份。只按数组下标读取本次引用，持久身份不依赖顺序和名称。
bool make_prefab(const cgltf_data& doc, const std::vector<std::string>& keys, caors::guid asset,
                 media_outputs& output) {
  auto generation = build_generation();
  if (!generation)
    return false;
  scene::prefab_library library;
  auto& records = library[asset].contents.objects;
  std::set<caors::guid> objects, renderers;
  std::size_t slots = 0;
  auto lookup = [&](size_t index) { return output.metadata.entries.at(keys[index]).asset; };
  auto visit = [&](auto&& self, const cgltf_node& node, std::optional<scene::object_address> parent,
                   std::uint32_t order, unsigned depth) -> bool {
    auto key = stable_id(doc, node.extras, "gneiss_id");
    if (!key || !*key || depth > 128 || !objects.insert(*key).second || node.has_matrix ||
        node.camera || node.light || node.has_mesh_gpu_instancing || node.weights_count)
      return false;
    auto id = caors::guid::v5(asset, key->string());
    scene::object_address address{{}, id};
    scene::object_record record{
        address, parent, order, node.name && *node.name ? node.name : "Node", true, {}};
    auto append_component = [&]<class T>(T& value, caors::guid instance,
                                         caors::stable_type_id type) {
      auto plan = generation->plan<T>();
      if (!plan)
        return false;
      auto captured = plan->capture(caors::meta::make_any_ref(plan->root_type(), value));
      if (!captured)
        return false;
      record.components.push_back({instance, type, std::move(*captured)});
      return true;
    };
    caors::transform pose;
    auto t = node.translation;
    auto q = node.rotation;
    auto s = node.scale;
    pose.translation = {t[0], t[1], t[2]};
    pose.rotation = {q[3], q[0], q[1], q[2]};
    pose.scale = {s[0], s[1], s[2]};
    if (!append_component(pose, caors::guid::v5(id, "transform"),
                          caors::declared_stable_type_id<caors::transform>()))
      return false;
    if (node.mesh) {
      auto renderer = stable_id(doc, node.extras, "gneiss_renderer_id");
      if (!renderer || !*renderer || !renderers.insert(*renderer).second)
        return false;
      // 同一网格可被大量节点复用，限制展开前的引用总数。
      slots += node.mesh->primitives_count;
      if (slots > 65536)
        return false;
      mesh_renderer_description d{};
      d.geometry = ref<mesh>{lookup(node.mesh - doc.meshes)};
      for (size_t i = 0; i < node.mesh->primitives_count; ++i) {
        auto mat = node.mesh->primitives[i].material;
        if (!mat)
          return false;
        auto slot =
            ref<material>{lookup(doc.meshes_count + doc.images_count + (mat - doc.materials))};
        if (i)
          d.additional_surfaces.push_back(slot);
        else
          d.surface = slot;
      }
      if (!append_component(d, caors::guid::v5(id, "renderer." + renderer->string()),
                            mesh_renderer_description::component_type))
        return false;
    }
    records.push_back(std::move(record));
    for (size_t i = 0; i < node.children_count; ++i)
      if (!self(self, *node.children[i], address, static_cast<std::uint32_t>(i), depth + 1))
        return false;
    return true;
  };
  auto& scene_root = doc.scenes[0];
  for (size_t i = 0; i < scene_root.nodes_count; ++i)
    if (!visit(visit, *scene_root.nodes[i], {}, static_cast<std::uint32_t>(i), 0))
      return false;
  if (records.size() != doc.nodes_count || !scene::scan_references(records, *generation))
    return false;
  auto source = prefab_source(output.metadata.source, ref<scene::prefab_asset>{asset}, library);
  if (!source || source->json.size() > (16u << 20))
    return false;
  output.bytes += source->json.size();
  output.prefabs.emplace(asset, std::move(source->json));
  return output.bytes <= (128u << 20);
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

// 同一个材质可绑定多个槽。差异只依据同一网格内的槽 GUID，重排不构成冲突。
std::string slot_conflict(const source_object& row, const identities& previous,
                          const std::string& key) {
  auto old = previous.slots.find(key);
  if (old == previous.slots.end() || std::ranges::is_permutation(row.slots, old->second))
    return {};
  auto text = row.locator + " 网格 " + previous.entries.at(key).asset.string();
  for (auto id : old->second)
    if (std::ranges::find(row.slots, id) == row.slots.end())
      text += " 缺少 " + id.string();
  for (auto id : row.slots)
    if (std::ranges::find(old->second, id) == old->second.end())
      text += " 新增 " + id.string();
  return text;
}

outcome<identities> match_objects(const std::vector<source_object>& rows,
                                  const identities& previous, const std::string& version,
                                  std::optional<std::string_view> confirmation,
                                  std::vector<std::string>& keys, caors::guid base,
                                  std::string* detail) {
  const auto invalid = caors::unexpected{problem::invalid_input};
  choices selected;
  if (confirmation) {
    auto parsed = read_choices(*confirmation, header(previous, version, base));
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
    auto prefix = "glb." + row.locator.substr(0, row.locator.find('.')) + ".local.";
    std::string key;
    if (previous.locations.digest == version && previous.locations.keys.contains(row.locator)) {
      auto it = previous.locations.keys.find(row.locator);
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
    locations.keys.emplace(
        row.locator, source_location{key, previous.locations.digest == version &&
                                                  previous.locations.keys.contains(row.locator)
                                              ? previous.locations.keys.at(row.locator).hint
                                              : row.hint});
    keys.push_back(key);
  }
  slot_orders updates;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const auto& slots = rows[i].slots;
    if (previous.slots.contains(keys[i])) {
      auto conflict = slot_conflict(rows[i], previous, keys[i]);
      if (!conflict.empty()) {
        auto order = previous.slots.at(keys[i]);
        // 只给已消失的槽查找显式替代项。完整排列检查同时排除重复、遗漏和跨网格指派。
        if (order.size() == slots.size()) {
          for (auto& id : order) {
            if (std::ranges::find(slots, id) != slots.end())
              continue;
            auto choice =
                selected.assignments.extract("slot." + rows[i].locator + "." + id.string());
            if (!choice)
              break;
            auto replacement = caors::guid::parse(choice.mapped());
            if (!replacement || replacement->string() != choice.mapped())
              break;
            id = *replacement;
          }
        }
        if (!std::ranges::is_permutation(order, slots)) {
          if (detail)
            *detail = std::move(conflict);
          return invalid;
        }
        updates.emplace(keys[i], std::move(order));
      }
    } else if (!slots.empty()) {
      if (previous.entries.contains(keys[i])) {
        auto choice = selected.assignments.extract("slots." + rows[i].locator);
        if (!choice || choice.mapped() != "accept") {
          if (detail)
            *detail = "首次补齐 gneiss_slot_id，请用 --inspect-glb 核对槽序后填写 slots." +
                      rows[i].locator + " accept";
          return invalid;
        }
      }
      updates.emplace(keys[i], slots);
    }
  }
  if (!selected.assignments.empty())
    return invalid;
  auto next = reconcile(previous, keys, std::move(locations), base, updates);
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

outcome<std::string> inspect_glb(const std::string& data, const identities& previous,
                                 caors::guid base, std::string* detail) {
  if (detail)
    detail->clear();
  if (!base)
    base = previous.pbr_template;
  auto parsed = parse_glb(data);
  if (!parsed)
    return caors::unexpected{parsed.error()};
  auto bytes = data.size();
  auto rows = objects(**parsed, bytes, base, detail);
  if (!rows)
    return caors::unexpected{rows.error()};
  auto version = hex(digest(data));
  auto text = header(previous, version, base) + "\n";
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
    if (row.key.empty() &&
        (previous.locations.digest != version || !previous.locations.keys.contains(row.locator)))
      text += row.locator + " ?\n";
  }
  for (const auto& row : *rows) {
    if (row.slots.empty())
      continue;
    auto old = previous.slots.find(row.key);
    if (old != previous.slots.end() && old->second.size() == row.slots.size()) {
      for (auto id : old->second)
        if (std::ranges::find(row.slots, id) == row.slots.end())
          text += "slot." + row.locator + "." + id.string() + " ?\n";
    }
    if (!row.key.empty() && previous.entries.contains(row.key) && !previous.slots.contains(row.key))
      text += "slots." + row.locator + " ?\n";
  }
  {
    // 按源顺序列出绑定。持久键可跨导出对照，定位符仅在本次报告内有效。
    const auto& doc = **parsed;
    auto label = [&](std::size_t index) -> const std::string& {
      const auto& row = rows->at(index);
      return row.key.empty() ? row.locator : row.key;
    };
    const auto start = text.size();
    for (std::size_t i = 0; i < doc.meshes_count; ++i) {
      const auto& mesh = doc.meshes[i];
      const auto& row = rows->at(i);
      // 无持久网格键时，须等确认清单选定旧网格后才能比较。
      if (auto conflict = slot_conflict(row, previous, row.key); !conflict.empty())
        text += "# slot-conflict " + conflict + "\n";
      if (!row.slots.empty()) {
        text += "# slot-ids " + row.locator;
        for (auto id : row.slots)
          text += " " + id.string();
        text += "\n";
      }
      if (base) {
        text += "# slots " + label(i);
        for (std::size_t j = 0; j < mesh.primitives_count; ++j) {
          auto* mat = mesh.primitives[j].material;
          text += ' ';
          if (mat)
            text += label(doc.meshes_count + doc.images_count + (mat - doc.materials));
          else
            text += '-';
        }
        text += '\n';
      }
      // 确认文件上限为 1 MiB，预留换行转换、填写 GUID 和删除条目的空间。
      if (text.size() > (512u << 10)) {
        text.resize(start);
        text += "# slots omitted: report too large\n";
        break;
      }
    }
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
           std::optional<std::string_view> confirmation, caors::guid base, std::string* detail) {
  if (detail)
    detail->clear();
  if (!base)
    base = previous.pbr_template;
  if (previous.pbr_template && previous.pbr_template != base)
    return caors::unexpected{problem::invalid_input};
  auto parsed = parse_glb(data);
  if (!parsed)
    return caors::unexpected{parsed.error()};
  const auto& doc = **parsed;
  auto bytes = data.size();
  auto rows = objects(doc, bytes, base, detail);
  if (!rows)
    return caors::unexpected{rows.error()};
  std::vector<std::string> keys;
  auto source = digest(data);
  auto next = match_objects(*rows, previous, hex(source), confirmation, keys, base, detail);
  if (!next)
    return caors::unexpected{next.error()};
  // 同步恢复图元几何和默认材质顺序。只调整本次解析的副本，覆盖文档保持原样。
  for (std::size_t i = 0; i < doc.meshes_count; ++i) {
    auto& row = (*rows)[i];
    if (row.slots.empty())
      continue;
    const auto& order = next->slots.at(keys[i]);
    if (row.slots == order)
      continue;
    const auto& mesh = doc.meshes[i];
    for (std::size_t j = 0; j < order.size(); ++j) {
      auto pos = std::ranges::find(row.slots, order[j]) - row.slots.begin();
      std::swap(row.slots[j], row.slots[pos]);
      std::swap(mesh.primitives[j], mesh.primitives[pos]);
    }
    auto model = geometry(mesh);
    if (!model)
      return caors::unexpected{model.error()};
    row.content = std::move(*model);
  }
  auto result = std::make_shared<media_outputs>();
  result->metadata = std::move(*next);
  auto encoded = encode_identities(result->metadata);
  if (encoded.size() > (1u << 20))
    return caors::unexpected{problem::oversized};
  result->source_digest = source;
  result->metadata_digest = digest(encoded);
  result->bytes = bytes;
  for (std::size_t i = 0; i < rows->size(); ++i) {
    auto asset = result->metadata.entries.at(keys[i]).asset;
    if (keys[i].starts_with("glb.prefab.")) {
      if (!make_prefab(doc, keys, asset, *result))
        return caors::unexpected{problem::invalid_input};
      continue;
    }
    auto& content = (*rows)[i].content;
    if (auto* model = std::get_if<imported<mesh>>(&content)) {
      result->meshes.emplace(asset, std::move(*model));
      result->material_slots.emplace(asset, doc.meshes[i].primitives_count);
    } else if (auto* image = std::get_if<imported<texture>>(&content))
      result->images.emplace(asset, std::move(*image));
    else {
      auto& surface = std::get<pbr_source>(content);
      for (auto& [parameter, index] : surface.images) {
        auto image_key = keys[doc.meshes_count + index];
        surface.instance.overrides.emplace(
            parameter, ref<texture>{result->metadata.entries.at(image_key).asset});
      }
      result->materials.emplace(asset, std::move(surface.instance));
    }
  }
  return std::shared_ptr<const media_outputs>(std::move(result));
}
}
