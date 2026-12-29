// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "material.h"
#include "identity.h"
#include "tinted.h"
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <cstdlib>
#include <fstream>
#include <gneiss/resource/media/material_io.h>
#include <granit/shader_tools/library.h>
#include <iostream>
#include <limits>
#include <set>
#include <source_location>

namespace {
using namespace gneiss;
using namespace asset::tools;
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok) {
    std::cerr << "材质校验失败 " << at.line() << std::endl;
    std::exit(EXIT_FAILURE);
  }
}
void check_retention(const source_input& shader, granit::shader_tools::validation_tools tools) {
  auto id = shader.asset_id;
  identities settings{shader.source_id, 1, {{"shader", {id}}}, {{"lit", {"vs", "fs"}}}};
  auto mode = caors::guid::v5(id, "mode");
  auto second = caors::guid::v5(id, "second");
  settings.features[mode] = {"Mode", "MODE", 0, {{0, 0}, {1, 9}}, {"lit"}};
  settings.features[second] = {"Other", "OTHER", 0, {}, {"lit"}};
  for (std::uint32_t i = 0; i <= 32; ++i)
    settings.features.at(second).domain.emplace(i, i);
  settings.programs.at("lit").material_only = true;
  check(!plan_slang(shader, {}, tools, settings));
  shader_requests needed{{"lit", {{{mode, 0}, {second, 0}}, {{mode, 1}, {second, 32}}}}};
  auto demand = [&] { return plan_slang(shader, {}, tools, settings, needed); };
  auto subset = demand();
  check(bool(subset));
  auto bytes = subset->compile();
  check(bool(bytes));
  auto entries = granit::shader_tools::inspect_library(bytes->view());
  // 2 × 33 种可能组合中只交付两组，两个目标各保留两项。
  check(entries.ok() && entries.value().size() == 4);
  for (auto format : {granit::gpu::shader_format::spirv, granit::gpu::shader_format::wgsl}) {
    std::set<caors::vector<std::byte>> keys;
    for (auto& entry : entries.value())
      if (entry.format == format)
        keys.insert(entry.selection);
    check(keys.size() == 2);
  }
  needed["lit"].insert(feature_values{});
  auto same = demand();
  check(same && same->fingerprint == subset->fingerprint);
  needed["lit"].insert({{mode, 0}, {second, 32}});
  auto extra = demand();
  check(extra && extra->fingerprint != subset->fingerprint);
  needed["lit"].insert({{mode, 2}});
  check(!demand());
}
}
int main(int argc, char** argv) {
  check(argc == 3 || argc == 4);
  source_input input{caors::guid::v5(tinted::shader, "source"),
                     tinted::shader,
                     R"(
[shader("vertex")]
float4 vs(uint id : SV_VertexID) : SV_Position {
  float2 p = float2(id == 1 ? 0.75 : (id == 0 ? -0.75 : 0), id == 2 ? 0.75 : -0.75);
  return float4(p, 0, 1);
}
[[vk::binding(0,0)]] cbuffer Surface {
  float4 baseColor;
  float4 maskColor;
  float4 gainColor;
};
[shader("fragment")]
float4 fs() : SV_Target0 { return baseColor * maskColor * gainColor; }
)",
                     {},
                     kind::shader};
  if (argc == 3)
    check_retention(input, {argv[1], argv[2]});
  auto textured = input;
  textured.json.insert(textured.json.find("[shader(\"fragment"), R"(
[[vk::binding(1,0)]] Texture2D<float4> albedo;
[[vk::binding(2,0)]] SamplerState pointFilter;
[[vk::binding(4,0)]] Texture2D<float4> detailMap;
[[vk::binding(3,0)]] SamplerState smoothFilter;
)");
  textured.json.insert(
      textured.json.find("baseColor *"),
      "albedo.Sample(pointFilter, float2(0.375, 0.5)) * "
      // 粉黑两像素的第一级红色为 128。只有第零级时采样会钳制到纯红。
      "(abs(detailMap.SampleLevel(pointFilter, float2(0.25, 0.5), 1).r - 0.502) < 0.01 ? 1.0 : "
      "0.0) * "
      "detailMap.Sample(pointFilter, float2(0.25, 0.5)).r * "
      "(detailMap.Sample(smoothFilter, float2(0.375, 0.5)).r < 0.9 ? 1.0 : 0.0) * ");
  auto probe = compile_slang_program(textured, {}, {argv[1], argv[2]});
  check(bool(probe));
  auto shader = compile_slang_program(input, {}, {argv[1], argv[2]});
  check(bool(shader));
  auto definition = tinted::definition();
  auto instance = tinted::instance();
  auto resolve = [&] { return resolve_material(tinted::base, definition, instance, *shader); };
  auto values = resolve();
  if (!values)
    std::cerr << static_cast<int>(values.error().reason) << " " << values.error().field
              << std::endl;
  check(values && values->size() == 3 && std::get<caors::vec4>(values->at(tinted::tint)).r == 1);
  auto reject = [&](material_error reason,
                    std::source_location where = std::source_location::current()) {
    auto result = resolve();
    check(!result && result.error().reason == reason && result.error().template_id == tinted::base,
          where);
    definition = tinted::definition();
    instance = tinted::instance();
  };
  definition.parameters.back().name = "Renamed";
  std::swap(definition.parameters.front(), definition.parameters.back());
  check(*resolve() == *values);
  instance.overrides[tinted::mask] = definition.parameters.back().initial;
  definition.parameters.back().initial = caors::vec4{0};
  check(*resolve() == *values);
  instance.overrides.erase(tinted::mask);
  check(*resolve() != *values);
  instance.base = asset::ref<material_template>{tinted::shader};
  reject(material_error::wrong_template);
  definition.passes.front().program = "missing";
  reject(material_error::wrong_program);
  definition.shader = {};
  reject(material_error::wrong_program);
  definition.parameters[0].id = {};
  reject(material_error::invalid_parameter);
  definition.parameters[0].id = tinted::gain;
  reject(material_error::invalid_parameter);
  definition.parameters[0].name = "Gain";
  reject(material_error::invalid_parameter);
  definition.parameters[0].field = "baseColor";
  reject(material_error::invalid_parameter);
  instance.overrides[tinted::shader] = 1.f;
  reject(material_error::invalid_override);
  instance.overrides[tinted::tint] = 1.f;
  reject(material_error::invalid_override);
  instance.overrides[tinted::tint] = caors::vec4{std::numeric_limits<float>::infinity()};
  reject(material_error::invalid_override);
  definition.parameters[0].field = "missing";
  reject(material_error::incompatible_layout);
  definition.parameters[0].initial = 1.f;
  reject(material_error::incompatible_layout);
  definition.parameters.erase(definition.parameters.begin());
  reject(material_error::incompatible_layout);
  auto ambiguous = *shader;
  for (auto& target : ambiguous.program.targets)
    for (auto& entry : target.entries) {
      auto& resources = entry.layout.resources;
      if (!resources.empty()) {
        auto duplicate = resources.front();
        ++duplicate.binding;
        resources.push_back(std::move(duplicate));
      }
    }
  check(!resolve_material(tinted::base, definition, instance, ambiguous));
  auto corrupt = *shader;
  for (auto& target : corrupt.program.targets)
    if (target.profile.format == granit::gpu::shader_format::wgsl)
      for (auto& entry : target.entries)
        if (entry.paired_layout && !entry.paired_layout->resources.empty())
          entry.paired_layout->resources[0].fields[0].scalar =
              granit::shader_tools::scalar_kind::uint32;
  auto bad = resolve_material(tinted::base, definition, instance, corrupt);
  check(!bad && bad.error().target == granit::gpu::shader_format::wgsl &&
        bad.error().parameter == tinted::tint);
  // 标量与向量分别从逻辑类型匹配，不能只比较字节长度。
  auto scalar_source = input;
  auto at = scalar_source.json.find("float4 gainColor");
  check(at != std::string::npos);
  scalar_source.json.replace(at, 6, "float");
  auto scalar = compile_slang_program(scalar_source, {}, {argv[1], argv[2]});
  check(bool(scalar));
  check(!resolve_material(tinted::base, definition, instance, *scalar));
  definition.parameters[1].initial = 1.f;
  instance.overrides[tinted::gain] = 0.5f;
  auto adjusted = resolve_material(tinted::base, definition, instance, *scalar);
  check(adjusted && std::get<float>(adjusted->at(tinted::gain)) == 0.5f);
  auto json = [](const auto& item) {
    auto value = encode_material(item);
    check(bool(value));
    auto encoded = caors::serialization::json::encode(*value);
    check(bool(encoded));
    return std::string(encoded->data(), encoded->size());
  };
  check(decode_material(*encode_material(instance))->overrides == instance.overrides);
  instance.overrides[tinted::gain] = std::numeric_limits<float>::quiet_NaN();
  check(!encode_material(instance));
  definition.parameters.front().id = tinted::gain;
  check(!encode_material(definition));
  definition = tinted::definition();
  instance = tinted::instance();
  source_input base{caors::guid::v5(tinted::base, "source"),
                    tinted::base,
                    json(definition),
                    {},
                    kind::render_template};
  source_input surface{caors::guid::v5(tinted::surface, "source"),
                       tinted::surface,
                       json(instance),
                       {},
                       kind::render_material};
  auto sampled = definition;
  sampled.parameters.front().initial = caors::vec4{1};
  sampled.parameters.push_back(
      {tinted::albedo, "Albedo", "albedo", asset::ref<texture>{tinted::green}});
  sampled.parameters.push_back(
      {tinted::filter, "Filter", "pointFilter", sampler_desc::uniform(sampler_filter::linear)});
  sampled.parameters.push_back(
      {tinted::detail_map, "Detail", "detailMap", asset::ref<texture>{tinted::pink}});
  sampled.parameters.push_back(
      {tinted::smooth, "Smooth", "smoothFilter", sampler_desc::uniform(sampler_filter::linear)});
  auto override_image = instance;
  override_image.overrides[tinted::albedo] = asset::ref<texture>{tinted::pink};
  override_image.overrides[tinted::filter] = sampler_desc::uniform(sampler_filter::nearest);
  // 模板和覆盖应保留独立的过滤与寻址配置。
  auto mixed = sampler_desc::uniform(sampler_filter::linear);
  mixed.address_u = sampler_address::repeat;
  mixed.address_v = sampler_address::mirror_repeat;
  mixed.mip_filter = sampler_filter::nearest;
  auto extended = sampled;
  extended.parameters.back().initial = mixed;
  auto encoded_template = encode_material(extended);
  check(bool(encoded_template));
  auto decoded_template = decode_material_template(*encoded_template);
  check(decoded_template &&
        std::get<sampler_desc>(decoded_template->parameters.back().initial) == mixed);
  auto custom = override_image;
  custom.overrides[tinted::filter] = mixed;
  auto encoded_instance = encode_material(custom);
  check(bool(encoded_instance));
  auto decoded_instance = decode_material(*encoded_instance);
  check(decoded_instance &&
        std::get<sampler_desc>(decoded_instance->overrides.at(tinted::filter)) == mixed);
  mixed.address_u = static_cast<sampler_address>(99);
  custom.overrides[tinted::filter] = mixed;
  check(!encode_material(custom));
  auto cooked = sampled;
  auto selected = resolve_material(tinted::base, sampled, override_image, *probe,
                                   &cooked.passes.front().bindings);
  check(cooked.passes.front().bindings.size() == 4);
  check(cooked.passes.front().bindings.at(tinted::detail_map).spirv == 4);
  auto saved = encode_material(cooked);
  check(saved &&
        decode_material_template(*saved)->passes.front().bindings.at(tinted::detail_map).wgsl ==
            cooked.passes.front().bindings.at(tinted::detail_map).wgsl);
  // 新版反射将纹理统一为一种绑定。相同槽号不能替代维度、采样类型和采样器类别检查。
  auto reject_sampling = [&](std::string_view name, granit::gpu::sampling_layout sampling) {
    auto incompatible = *probe;
    for (auto& target : incompatible.program.targets)
      if (target.profile.format == granit::gpu::shader_format::wgsl)
        for (auto& entry : target.entries)
          if (entry.paired_layout)
            for (auto& resource : entry.paired_layout->resources)
              if (resource.name == name)
                resource.sampling = sampling;
    check(!resolve_material(tinted::base, sampled, instance, incompatible));
  };
  reject_sampling("detailMap", {.dimension = granit::gpu::view_dimension::cube});
  reject_sampling("detailMap", {.dimension = granit::gpu::view_dimension::d2_array});
  reject_sampling("detailMap", {.sample_type = granit::gpu::texture_sample_type::depth});
  reject_sampling("pointFilter", {.sampler = granit::gpu::sampler_kind::comparison});
  // 两端的绑定号允许不同，位置随参数 GUID 保存。
  auto remapped = *probe;
  for (auto& target : remapped.program.targets)
    if (target.profile.format == granit::gpu::shader_format::wgsl)
      for (auto& entry : target.entries)
        if (entry.paired_layout)
          for (auto& resource : entry.paired_layout->resources)
            if (resource.name == "detailMap")
              resource.binding = 9;
  check(bool(resolve_material(tinted::base, sampled, instance, remapped,
                              &cooked.passes.front().bindings)));
  check(cooked.passes.front().bindings.at(tinted::detail_map).wgsl == 9 &&
        cooked.passes.front().bindings.at(tinted::detail_map).spirv == 4);
  cooked.passes.front().bindings.at(tinted::detail_map).wgsl =
      cooked.passes.front().bindings.at(tinted::albedo).wgsl;
  check(!encode_material(cooked));
  cooked.passes.front().bindings.at(tinted::detail_map).wgsl = 9;
  cooked.passes.front().bindings.erase(tinted::filter);
  check(!encode_material(cooked));
  check(selected &&
        std::get<asset::ref<texture>>(selected->at(tinted::albedo)).id() == tinted::pink);
  check(!resolve_material(tinted::base, sampled, instance, *shader));
  auto bad_layout = sampled;
  std::swap(bad_layout.parameters[3].field, bad_layout.parameters[4].field);
  check(!resolve_material(tinted::base, bad_layout, instance, *probe));
  bad_layout.parameters.back().initial = sampler_desc::uniform(static_cast<sampler_filter>(99));
  check(!encode_material(bad_layout));
  bad_layout.parameters.back().initial = asset::ref<texture>{};
  check(!encode_material(bad_layout));
  auto current = encode_material(sampled);
  check(bool(current));
  caors::record_field legacy_fields[] = {
      {"shader", caors::value{tinted::shader}},
      {"program", *caors::value::text("default")},
      {"parameters", current->find_field("parameters")->content}};
  auto legacy = caors::value::record(current->as_record()->type, legacy_fields);
  check(bool(legacy));
  auto upgraded = decode_material_template(*legacy);
  check(upgraded && upgraded->passes == sampled.passes);
  auto rewritten = encode_material(*upgraded);
  check(rewritten && rewritten->find_field("passes") && !rewritten->find_field("program"));
  // 旧版将物理绑定附在公共参数记录。读取后应迁移到绘制项。
  auto previous = decode_material_template(*saved);
  check(bool(previous));
  auto old_params = current->find_field("parameters")->content.as_sequence();
  std::vector<caors::sequence_element> old_entries;
  for (std::size_t old_params_index = 0; old_params_index < old_params->size();
       ++old_params_index) {
    const auto element_id = *old_params->identity_at(old_params_index);
    const auto& element = (*old_params)[old_params_index];
    auto& mappings = previous->passes.front().bindings;
    auto mapping = mappings.find(element_id);
    if (mapping == mappings.end()) {
      old_entries.push_back({element_id, element});
      continue;
    }
    auto& original = element.as_record()->fields;
    std::vector<caors::record_field> fields(original.begin(), original.end());
    fields.push_back({"spirv", caors::value{std::uint64_t{mapping->second.spirv}}});
    fields.push_back({"wgsl", caors::value{std::uint64_t{mapping->second.wgsl}}});
    old_entries.push_back({element_id, *caors::value::record({}, fields)});
  }
  legacy_fields[2].content = *caors::value::sequence(caors::sequence_mode::identified, old_entries);
  auto old_bound = caors::value::record(current->as_record()->type, legacy_fields);
  auto migrated = decode_material_template(*old_bound);
  check(migrated && migrated->passes == previous->passes);
  sampled.passes = {{"surface", "default"},
                    {"sequence", "default"},
                    {"sequence", "swap"},
                    {"sequence", "default"}};
  check(sampled.select("sequence").empty() && sampled.select("missing").empty());
  auto persisted = encode_material(sampled);
  check(persisted && decode_material_template(*persisted)->passes == sampled.passes);
  check(sampled.select("sequence", pass_selection::ordered) == std::vector<std::size_t>{1, 2, 3});
  auto malformed = sampled;
  malformed.passes.front().usage.clear();
  check(!encode_material(malformed));
  malformed = sampled;
  malformed.passes[0].fields.emplace(tinted::tint, "duplicate");
  check(!encode_material(malformed));
  for (auto& p : sampled.parameters) {
    for (auto& pass : sampled.passes)
      pass.fields.emplace(p.id, p.field);
    p.field.clear();
  }
  sampled.passes.insert(sampled.passes.begin() + 3,
                        material_pass{"sequence",
                                      "default",
                                      asset::ref<shader_archive>{tinted::other_shader},
                                      {{tinted::tint, "color"},
                                       {tinted::albedo, "imageMap"},
                                       {tinted::filter, "imageFilter"}}});
  // 同一程序在不同绘制项使用不同状态，不能按程序合并。
  sampled.passes[1].state = {depth_compare::less, true};
  sampled.passes[2].state = {depth_compare::equal, false};
  sampled.passes[3].state = {depth_compare::greater, false};
  auto rejected = sampled.passes[2];
  rejected.state = {depth_compare::less, false};
  rejected.state.raster = {face_culling::none, front_winding::clockwise, 1, 1.f};
  sampled.passes[2].state.raster = {face_culling::back, front_winding::counter_clockwise};
  sampled.passes.back().state.raster = {face_culling::front, front_winding::clockwise};
  auto blended = sampled.passes[2];
  blended.program = "soft";
  blended.state = {depth_compare::equal, false, color_blend::source_over};
  sampled.passes.back().state.depth = depth_compare::equal;
  sampled.passes.insert(sampled.passes.end() - 1, {rejected, blended});
  malformed = sampled;
  for (auto raster : {material_raster{static_cast<face_culling>(3)},
                      material_raster{face_culling::none, static_cast<front_winding>(2)},
                      material_raster{.constant = 1},
                      material_raster{.slope = std::numeric_limits<float>::infinity()}}) {
    malformed.passes.front().state.raster = raster;
    check(!encode_material(malformed));
  }
  for (auto invalid : {material_state{depth_compare::disabled, true},
                       material_state{depth_compare::less, true, color_blend::source_over},
                       material_state{static_cast<depth_compare>(99), false},
                       material_state{depth_compare::equal, false, static_cast<color_blend>(99)}}) {
    malformed.passes.front().state = invalid;
    check(!encode_material(malformed));
  }
  malformed.passes.front().state = {depth_compare::always, false, color_blend::premultiplied_over};
  auto premultiplied = encode_material(malformed);
  check(premultiplied && decode_material_template(*premultiplied)->passes == malformed.passes);
  auto multi = encode_material(sampled);
  check(multi && decode_material_template(*multi)->passes == sampled.passes);
  malformed = sampled;
  malformed.passes[3].fields[tinted::albedo] = "color";
  check(!encode_material(malformed));
  malformed = sampled;
  malformed.passes[3].fields[tinted::green] = "unknown";
  check(!encode_material(malformed));
  if (argc == 4) {
    auto mode = caors::guid::v5(tinted::shader, "mode");
    auto param = caors::guid::v5(tinted::base, "switch");
    sampled.parameters.push_back({param, "Mode", "", 0.f});
    sampled.passes[2].feature_parameters.emplace(mode, param);
    override_image.overrides[param] = 1.f;
    auto invalid = sampled;
    invalid.passes[2].features.emplace(mode, 0);
    check(!encode_material(invalid));
    invalid = sampled;
    invalid.parameters.back().initial = 0.5f;
    check(!encode_material(invalid));
    auto fragment = textured.json.find("[shader(\"fragment");
    auto expression = textured.json.find("return ", fragment) + 7;
    auto end = textured.json.find(';', expression);
    textured.json += "\n[shader(\"fragment\")] float4 alternate() : SV_Target0 { return (" +
                     textured.json.substr(expression, end - expression) +
                     ")\n#ifndef COLOR_MODE\n#define COLOR_MODE 0\n#endif\n#if COLOR_MODE == "
                     "9\n.rbga\n#endif\n; }\n";
    textured.json += "\n[shader(\"fragment\")] float4 softFs() : SV_Target0 { float4 c = (" +
                     textured.json.substr(expression, end - expression) +
                     ").rbga; return float4(c.rgb,0.5); }\n";
    std::reverse(sampled.parameters.begin(), sampled.parameters.end());
    base.json = json(sampled);
    surface.json = json(override_image);
    auto write = [&](const char* name, const char* role, const source_input& item, caors::guid id) {
      auto path = std::filesystem::path(argv[3]) / name;
      std::ofstream file(path, std::ios::binary);
      file << item.json;
      file.close();
      path += ".meta";
      std::ofstream meta(path, std::ios::binary);
      identities ids{caors::guid::v5(id, "source"), 1, {{role, {id, false}}}};
      if (id == tinted::shader) {
        ids.programs = {
            {"default", {"vs", "fs"}}, {"swap", {"vs", "alternate"}}, {"soft", {"vs", "softFs"}}};
        ids.programs.at("swap").material_only = true;
        ids.features[mode] = {"Mode", "COLOR_MODE", 0, {{0, 0}, {1, 9}}, {"swap"}};
      }
      auto encoded = encode_identities(ids);
      check(!encoded.empty() && parse_identities(encoded) == ids);
      meta << encoded;
      meta.close();
      check(file && meta);
    };
    write("tinted.slang", "shader", textured, tinted::shader);
    auto other = input;
    auto z = other.json.find("float4(p, 0, 1)");
    check(z != std::string::npos);
    other.json.replace(z, 15, "float4(p, 0.5, 1)");
    other.json.resize(other.json.find("[[vk::binding"));
    other.json += R"(
[[vk::binding(0,0)]] cbuffer Other { float4 color; };
[[vk::binding(5,0)]] Texture2D<float4> imageMap;
[[vk::binding(6,0)]] SamplerState imageFilter;
[shader("fragment")]
float4 fs() : SV_Target0 {
  return (color * imageMap.Sample(imageFilter,float2(0.375,0.5))).gbra;
}
)";
    write("other.slang", "shader", other, tinted::other_shader);
    source_input pixels{{}, {}, std::string("P6\n2 1\n255\n", 11), {}, kind::image};
    pixels.json.append("\0\xff\0\0\xff\0", 6);
    write("green.ppm", "texture", pixels, tinted::green);
    pixels.json.resize(11);
    pixels.json.append("\xff\0\xff\0\0\0", 6);
    write("pink.ppm", "texture", pixels, tinted::pink);
    write("base.json", "material_template", base, tinted::base);
    write("surface.json", "material", surface, tinted::surface);
    surface.json = json(instance);
    write("inherited.json", "material", surface, tinted::inherited);
    auto shared = instance;
    shared.overrides[tinted::filter] = sampler_desc::uniform(sampler_filter::nearest);
    surface.json = json(shared);
    write("shared.json", "material", surface, tinted::shared);
    using standard = tinted::standard_ids;
    auto program_id = caors::guid::v5(tinted::surface_id, "shader");
    auto template_id = caors::guid::v5(tinted::surface_id, "template");
    material_template standard_base{
        asset::ref<shader_archive>{program_id},
        {{"surface", "default"}},
        {{standard::base_color, "Base", "base_color", caors::vec4{1, 0, 0, 1}},
         {standard::emission_metallic, "Emission", "emission_metallic", caors::vec4{}},
         {standard::surface_factors, "Factors", "surface_factors", caors::vec4{1, 1, 1, 0.5f}}}};
    material standard_instance{asset::ref<material_template>{template_id}, {}};
    base.json = json(standard_base);
    write("standard.json", "material_template", base, template_id);
    surface.json = json(standard_instance);
    write("draw.json", "material", surface, tinted::surface_id);
    standard_instance.overrides[standard::base_color] = caors::vec4{0, 1, 0, 1};
    surface.json = json(standard_instance);
    write("updated.json", "material", surface, tinted::surface_id);
    other.json = R"(
#include "granit/standard/slang/surface.slangh"
[shader("vertex")] float4 vs(uint i : SV_VertexID) : SV_Position {
  return float4(float(i),0,0,1);
}
[shader("fragment")] float4 fs() : SV_Target0 {
  return granit_surface.base_color * granit_surface.surface_factors + granit_surface.emission_metallic;
}
)";
    write("standard.slang", "shader", other, program_id);
    const auto map_id = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa10");
    const auto filter_id = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa11");
    auto stripes = caors::guid::v5(tinted::surface_id, "stripes");
    // 4×1 RGBA PNG。仅第三个蓝色像素不透明，其他三个红色像素完全透明。
    static constexpr unsigned char mask_png[]{
        137, 80, 78,  71,  13,  10,  26,  10,  0,   0,   0,   13,  73, 72,  68, 82,  0,  0,  0,
        4,   0,  0,   0,   1,   8,   6,   0,   0,   0,   249, 60,  15, 205, 0,  0,   0,  19, 73,
        68,  65, 84,  120, 156, 99,  248, 207, 192, 192, 0,   194, 64, 242, 63, 136, 6,  0,  42,
        230, 4,  252, 228, 98,  187, 151, 0,   0,   0,   0,   73,  69, 78,  68, 174, 66, 96, 130};
    pixels.json.assign(reinterpret_cast<const char*>(mask_png), sizeof(mask_png));
    write("stripes.png", "texture", pixels, stripes);
    standard_instance.alpha = surface_alpha::mask;
    standard_base.parameters.push_back(
        {map_id, "Map", "base_color_map", asset::ref<texture>{stripes}});
    standard_base.parameters.push_back({filter_id, "Filter", "base_color_sampler",
                                        sampler_desc::uniform(sampler_filter::nearest)});
    base.json = json(standard_base);
    write("mapped.json", "material_template", base, template_id);
    standard_instance.overrides[standard::base_color] = caors::vec4{1};
    standard_instance.coordinates[map_id] = texture_uv{1, {0.25f, 0.f}, {1.f, 1.f}, 0.f};
    surface.json = json(standard_instance);
    write("stripe.json", "material", surface, tinted::surface_id);
    other.json.insert(other.json.find("[shader(\"fragment"), R"(
[[vk::binding(1,0)]] Texture2D<float4> base_color_map;
[[vk::binding(2,0)]] SamplerState base_color_sampler;
)");
    other.json.insert(other.json.find("granit_surface.base_color"),
                      "base_color_map.Sample(base_color_sampler,float2(0.5,0.5)) * ");
    write("mapped.slang", "shader", other, program_id);
    // 共享顶点。中心扫描线左侧只有精细级的正方形覆盖，粗级三角形不覆盖。
    source_input triangle{
        {},
        {},
        "v -0.75 -0.75 0\nv 0.75 -0.75 0\nv 0 0.75 0\nv 0.75 0.75 0\nv -0.75 0.75 0\n"
        "g lod0\nf 1 2 4\nf 1 4 5\ng lod1\nf 1 2 4\ng lod2\nf 1 2 3\n",
        {},
        kind::geometry};
    write("triangle.obj", "mesh", triangle, tinted::shape_id);
    return 0;
  }
  cooker cook{gneiss::build_generation(),
              [&](const source_input& item, const shader_requests& requests) {
                return plan_slang(item, {}, {argv[1], argv[2]}, {}, requests);
              }};
  source_input sources[]{surface, base, input};
  auto first = cook.cook(sources, {}, 1);
  check(first && first->products.size() == 3);
  instance.overrides[tinted::mask] = definition.parameters.front().initial;
  auto explicit_value = encode_material(instance);
  check(bool(explicit_value));
  auto binary = caors::serialization::messagepack::encode(*explicit_value);
  check(bool(binary));
  auto decoded = caors::serialization::messagepack::decode(binary->view());
  check(bool(decoded));
  auto roundtrip = decode_material(*decoded);
  check(roundtrip && roundtrip->overrides == instance.overrides);
  roundtrip->overrides.erase(tinted::mask);
  check(json(*roundtrip) == surface.json);
  auto reject_tag = [&](caors::scoped_tag tag) {
    using caors::value;
    caors::map_entry entry{value{tinted::mask}, *value::tagged(tag, value{1.f})};
    caors::record_field fields[] = {{"template", value{tinted::base}},
                                    {"overrides", *value::map({&entry, 1})}};
    auto invalid = value::record(explicit_value->as_record()->type, fields);
    check(invalid && !decode_material(*invalid));
  };
  auto domain = caors::guid::literal("a53d4efa-e03c-4721-b829-0fb8708aad94");
  reject_tag({tinted::mask, 1});
  reject_tag({domain, 99});
  reject_tag({domain, 2});
  reject_tag({domain, 3});
  reject_tag({domain, 4});
  sources[0].json = json(instance);
  auto second = cook.cook(sources, {}, 2);
  check(bool(second));
  check(second->products.at({tinted::surface, 0}) != first->products.at({tinted::surface, 0}));
  for (auto id : {tinted::shader, tinted::base})
    check(second->products.at({id, 0}) == first->products.at({id, 0}));
  instance.overrides[tinted::mask] = 1.f;
  sources[0].json = json(instance);
  check(!cook.cook(sources, {}, 3));
  sources[0] = surface;
  definition.parameters.front().field = "missing";
  sources[1].json = json(definition);
  check(!cook.cook(sources, {}, 3));
  sources[1] = base;
  auto restored = cook.cook(sources, {}, 3);
  check(restored && restored->products == first->products);
}
