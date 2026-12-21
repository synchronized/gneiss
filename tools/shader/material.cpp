// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "material.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace gneiss::asset::tools {
namespace {
bool valid_value(const material_value& value) {
  if (auto* f = std::get_if<float>(&value))
    return std::isfinite(*f);
  if (auto image = std::get_if<ref<texture>>(&value))
    return !image->empty();
  if (auto filter = std::get_if<sampler_filter>(&value))
    return *filter == sampler_filter::nearest || *filter == sampler_filter::linear;
  auto& v = std::get<caors::vec4>(value);
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
}
}

caors::result<material_values, material_diagnostic>
resolve_material(caors::guid template_id, const material_template& definition,
                 const material& instance, const compiled_shader& shader) {
  namespace st = granit::shader_tools;
  namespace gpu = granit::gpu;
  using enum material_error;
  auto fail = [&](material_error reason, caors::guid id = {}, std::string field = {},
                  std::optional<gpu::shader_format> format = {}) {
    return caors::unexpected{material_diagnostic{reason, template_id, definition.shader.id(), id,
                                                 definition.program, std::move(field), format}};
  };
  if (!template_id || instance.base.id() != template_id)
    return fail(wrong_template);
  if (!shader.id || definition.shader.id() != shader.id || definition.program.empty() ||
      definition.program != shader.program.key.program || !shader.program.key.features.empty())
    return fail(wrong_program);
  material_values values;
  std::set<std::string> names, fields;
  for (auto& p : definition.parameters) {
    if (!p.id || !valid_value(p.initial) || p.field.empty() || !fields.insert(p.field).second ||
        (p.name && (p.name->empty() || !names.insert(*p.name).second)) ||
        !values.emplace(p.id, p.initial).second)
      return fail(invalid_parameter, p.id, p.field);
  }
  if (values.empty())
    return fail(invalid_parameter);
  for (auto& [id, value] : instance.overrides) {
    auto found = values.find(id);
    if (found == values.end())
      return fail(invalid_override, id);
    if (value.index() != found->second.index() || !valid_value(value)) {
      auto parameter = std::ranges::find(definition.parameters, id, &material_parameter::id);
      return fail(invalid_override, id, parameter->field);
    }
    found->second = value;
  }
  auto& targets = shader.program.targets;
  if (targets.size() != 2)
    return fail(incompatible_layout);
  for (auto format : {gpu::shader_format::spirv, gpu::shader_format::wgsl}) {
    auto target =
        std::ranges::find_if(targets, [&](auto& t) { return t.profile.format == format; });
    if (target == targets.end() || target->entries.size() != 2)
      return fail(incompatible_layout, {}, {}, format);
    const st::resource_layout* block = nullptr;
    const st::resource_layout *image = nullptr, *sampler = nullptr;
    bool vertex = false;
    for (auto& entry : target->entries) {
      if (entry.source.execution == st::stage::vertex)
        vertex = true;
      if (format == gpu::shader_format::wgsl && !entry.paired_layout)
        return fail(incompatible_layout, {}, {}, format);
      const auto& layout = format == gpu::shader_format::wgsl ? *entry.paired_layout : entry.layout;
      for (auto& resource : layout.resources) {
        if (entry.source.execution != st::stage::fragment)
          return fail(incompatible_layout, {}, resource.name, format);
        if (resource.kind == gpu::binding_kind::uniform_buffer && !block)
          block = &resource;
        else if (resource.kind == gpu::binding_kind::texture_2d && !image)
          image = &resource;
        else if (resource.kind == gpu::binding_kind::sampler && !sampler)
          sampler = &resource;
        else
          return fail(incompatible_layout, {}, resource.name, format);
      }
    }
    if (!vertex || !block || bool(image) != bool(sampler) ||
        (image && (image->group != block->group || sampler->group != block->group ||
                   image->binding == sampler->binding || image->binding == block->binding ||
                   sampler->binding == block->binding)) ||
        block->fields.size() + (image ? 2u : 0u) != values.size())
      return fail(incompatible_layout, {}, {}, format);
    for (auto& p : definition.parameters) {
      if (std::holds_alternative<ref<texture>>(p.initial) ||
          std::holds_alternative<sampler_filter>(p.initial)) {
        auto resource = std::holds_alternative<ref<texture>>(p.initial) ? image : sampler;
        if (!resource || resource->name != p.field)
          return fail(incompatible_layout, p.id, p.field, format);
        continue;
      }
      auto field = std::ranges::find(block->fields, p.field, &st::field_layout::name);
      auto lanes = std::holds_alternative<float>(p.initial) ? 1u : 4u;
      if (field == block->fields.end() || field->scalar != st::scalar_kind::float32 ||
          field->matrix.dimension || field->count != 1 || field->stride || field->lanes != lanes ||
          field->size != 4 * lanes)
        return fail(incompatible_layout, p.id, p.field, format);
    }
  }
  return values;
}
}
