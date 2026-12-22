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
                 const material& instance, const compiled_shader& shader,
                 std::map<caors::guid, material_binding>* bindings) {
  namespace st = granit::shader_tools;
  namespace gpu = granit::gpu;
  using enum material_error;
  const std::string_view program = shader.program.key.program;
  auto fail = [&](material_error reason, caors::guid id = {}, std::string_view field = {},
                  std::optional<gpu::shader_format> format = {}) {
    return caors::unexpected{material_diagnostic{reason, template_id, definition.shader.id(), id,
                                                 std::string(program), std::string(field), format}};
  };
  if (std::ranges::any_of(definition.passes, [](const auto& pass) { return !pass.state.valid(); }))
    return fail(invalid_parameter);
  if (!template_id || instance.base.id() != template_id)
    return fail(wrong_template);
  if (!shader.id || definition.shader.id() != shader.id || program.empty() ||
      std::ranges::none_of(definition.passes,
                           [&](auto& pass) { return matches_variant(pass, shader.program.key); }))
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
  std::map<caors::guid, material_binding> mapped;
  auto& targets = shader.program.targets;
  if (targets.size() != 2)
    return fail(incompatible_layout);
  for (auto format : {gpu::shader_format::spirv, gpu::shader_format::wgsl}) {
    auto target =
        std::ranges::find_if(targets, [&](auto& t) { return t.profile.format == format; });
    if (target == targets.end() || target->entries.size() != 2)
      return fail(incompatible_layout, {}, {}, format);
    const st::portable_interface* fragment = nullptr;
    const st::resource_layout* block = nullptr;
    std::map<std::string_view, const st::resource_layout*> resources;
    std::set<std::uint32_t> slots;
    std::size_t images = 0, samplers = 0;
    bool vertex = false;
    for (auto& entry : target->entries) {
      if (entry.source.execution == st::stage::vertex)
        vertex = true;
      if (format == gpu::shader_format::wgsl && !entry.paired_layout)
        return fail(incompatible_layout, {}, {}, format);
      const auto& layout = format == gpu::shader_format::wgsl ? *entry.paired_layout : entry.layout;
      if (entry.source.execution == st::stage::fragment)
        fragment = &layout;
      for (auto& resource : layout.resources) {
        if (entry.source.execution != st::stage::fragment ||
            resource.sampling != gpu::sampling_layout{})
          return fail(incompatible_layout, {}, resource.name, format);
        if (!slots.insert(resource.binding).second)
          return fail(incompatible_layout, {}, resource.name, format);
        if (resource.kind == gpu::binding_kind::uniform_buffer && !block) {
          block = &resource;
          continue;
        }
        if (resource.kind == gpu::binding_kind::texture)
          ++images;
        else if (resource.kind == gpu::binding_kind::sampler)
          ++samplers;
        else
          return fail(incompatible_layout, {}, resource.name, format);
        if (resource.name.empty() || !resources.emplace(resource.name, &resource).second)
          return fail(incompatible_layout, {}, resource.name, format);
      }
    }
    if (!vertex || !fragment || !block || bool(images) != bool(samplers) || images > 16 ||
        samplers > 16 || block->fields.size() + resources.size() != values.size())
      return fail(incompatible_layout, {}, {}, format);
    std::vector<granit::rendering::parameter_desc> parameters;
    std::vector<granit::rendering::resource_parameter_desc> slots_by_id;
    for (auto& p : definition.parameters) {
      auto name = p.name ? std::string_view(*p.name) : std::string_view{};
      if (std::holds_alternative<ref<texture>>(p.initial) ||
          std::holds_alternative<sampler_filter>(p.initial)) {
        auto it = resources.find(p.field);
        auto kind = std::holds_alternative<ref<texture>>(p.initial) ? gpu::binding_kind::texture
                                                                    : gpu::binding_kind::sampler;
        if (it == resources.end() || it->second->kind != kind || it->second->group != block->group)
          return fail(incompatible_layout, p.id, p.field, format);
        auto& pair = mapped[p.id];
        (format == gpu::shader_format::spirv ? pair.spirv : pair.wgsl) = it->second->binding;
        slots_by_id.push_back({p.id, name, kind, {it->second->binding}});
        resources.erase(it);
        continue;
      }
      if (auto number = std::get_if<float>(&p.initial))
        parameters.push_back({p.id, name, p.field, *number});
      else
        parameters.push_back({p.id, name, p.field, std::get<caors::vec4>(p.initial)});
    }
    auto family = template_id.string();
    auto resolved = st::resolve_material_layout(format, *fragment,
                                                {.family = family,
                                                 .parameters = parameters,
                                                 .resources = slots_by_id,
                                                 .group = block->group,
                                                 .binding = block->binding});
    if (!resolved)
      return fail(incompatible_layout, resolved.error().id, resolved.error().field, format);
    if (!resources.empty())
      return fail(incompatible_layout, {}, {}, format);
  }
  if (bindings)
    *bindings = std::move(mapped);
  return values;
}
}
