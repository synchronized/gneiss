// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "service.h"

namespace gneiss::rendering {
namespace gpu = granit::gpu;
namespace render = granit::rendering;
using issue = render::material_issue;

render::material_result<lighting_request>
service::prepare_lighting(const gpu::shader_program& program, gpu::texture_ref layers,
                          gpu::texture_ref environment, gpu::texture_ref shadow) {
  if (!program || !program->vertex || !program->fragment ||
      program->vertex->reflection.entries().size() != 1 ||
      program->fragment->reflection.entries().size() != 1)
    return caors::unexpected{issue::invalid_definition};
  const gpu::reflected_entry stages[]{program->vertex->reflection.entries().front(),
                                      program->fragment->reflection.entries().front()};
  auto depth = device_.query_format(gpu::texture_format::depth32_float);
  if (!depth || !depth->comparison || !device_.check_shader_bindings(stages))
    return caors::unexpected{issue::incompatible};
  // 对照 lighting.slangh 校验组零。其他组的布局由绘制方提供。
  constexpr gpu::sampling_layout expected[]{{.dimension = gpu::view_dimension::d2_array},
                                            {.dimension = gpu::view_dimension::cube},
                                            {.sample_type = gpu::texture_sample_type::depth},
                                            {},
                                            {.sampler = gpu::sampler_kind::comparison}};
  std::array<gpu::binding_layout, 5> layout{};
  unsigned seen = 0;
  for (auto& stage : stages) {
    for (auto& slot : stage.bindings) {
      if (slot.group != 0)
        continue;
      auto i = slot.binding;
      if (stage.stage != gpu::shader_stage::fragment || i >= layout.size() || (seen & (1u << i)) ||
          slot.kind != (i < 3 ? gpu::binding_kind::texture : gpu::binding_kind::sampler) ||
          slot.sampling != expected[i])
        return caors::unexpected{issue::incompatible};
      seen |= 1u << i;
      layout[i] = {i, slot.kind, slot.visibility, 0, false, slot.sampling};
    }
  }
  if (seen != 31)
    return caors::unexpected{issue::incompatible};
  lighting_request result(device_);
  result.layout_ = device_.request_bind_group_layout(layout);
  result.views_[0] =
      device_.request_texture_view(layers, {.dimension = gpu::view_dimension::d2_array});
  result.views_[1] = device_.request_texture_view(
      environment, {.layer_count = 6, .dimension = gpu::view_dimension::cube});
  result.views_[2] = device_.request_texture_view(shadow, {.mip_count = 1, .layer_count = 1});
  result.filters_[0] = device_.request_sampler(
      {gpu::filter_mode::linear, gpu::filter_mode::linear, gpu::filter_mode::linear});
  result.filters_[1] = device_.request_sampler({.compare = gpu::compare_mode::less_equal});
  return result;
}

std::optional<render::material_result<lighting_binding>> lighting_request::poll() {
  if (done_)
    return caors::unexpected{issue::stale};
  auto ready = [&](auto& request, auto& resource) {
    if (!resource.empty())
      return true;
    auto item = request.try_take();
    if (!item)
      return false;
    if (!*item) {
      done_ = true;
      return false;
    }
    resource = std::move(**item);
    return true;
  };
  auto status = [&]() -> std::optional<render::material_result<lighting_binding>> {
    if (done_)
      return caors::unexpected{issue::invalid_resource};
    return {};
  };
  if (!binding_) {
    if (!ready(layout_, pending_.layout))
      return status();
    for (std::size_t i = 0; i < views_.size(); ++i)
      if (!ready(views_[i], pending_.views[i]))
        return status();
    for (std::size_t i = 0; i < filters_.size(); ++i)
      if (!ready(filters_[i], pending_.filters[i]))
        return status();
    gpu::binding entries[] = {{0, pending_.views[0].ref()},
                              {1, pending_.views[1].ref()},
                              {2, pending_.views[2].ref()},
                              {3, pending_.filters[0].ref()},
                              {4, pending_.filters[1].ref()}};
    group_ = device_.request_bind_group(pending_.layout.ref(), entries);
    binding_ = true;
  }
  if (!ready(group_, pending_.group))
    return status();
  done_ = true;
  return std::move(pending_);
}
}
