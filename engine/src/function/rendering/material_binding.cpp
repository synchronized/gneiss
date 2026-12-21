// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "material_binding.h"
#include "shader.h"

namespace gneiss::rendering {
namespace gpu = granit::gpu;
namespace render = granit::rendering;
using issue = render::material_issue;

caors::task<asset::result<material_input>> read_material(asset::manager& assets,
                                                         asset::material_residency surface) {
  if (!surface.definition || !surface.instance || !surface.shader || surface.textures.size() > 1)
    co_return caors::unexpected{asset::error::decode};
  auto data = co_await assets.read_chunk_async(surface.shader, 1);
  if (!data)
    co_return caors::unexpected{data.error()};
  auto program = load_graphics_program(data->view(), surface.definition->shader.id(),
                                       surface.definition->program);
  if (!program)
    co_return caors::unexpected{asset::error::decode};
  std::optional<asset::chunk> pixels;
  if (!surface.textures.empty()) {
    auto block = co_await assets.read_chunk_async(surface.textures.begin()->second, 1);
    if (!block)
      co_return caors::unexpected{block.error()};
    pixels.emplace(std::move(*block));
  }
  co_return material_input{std::move(surface), std::move(program), std::move(pixels)};
}

render::material_result<material_request> material_request::begin(gpu::device& device,
                                                                  const material_input& input) {
  auto& surface = input.surface;
  if (!surface.definition || !surface.instance || !surface.shader ||
      surface.definition.reference() != surface.instance->base ||
      surface.shader.reference() != surface.definition->shader || !input.program ||
      !input.program->fragment || input.program->fragment->reflection.entries().size() != 1)
    return caors::unexpected{issue::invalid_definition};
  const gpu::shader_binding *block = nullptr, *image = nullptr, *sampler = nullptr;
  for (auto& slot : input.program->fragment->reflection.entries().front().bindings) {
    if (slot.kind == gpu::binding_kind::uniform_buffer && !block)
      block = &slot;
    else if (slot.kind == gpu::binding_kind::texture_2d && !image)
      image = &slot;
    else if (slot.kind == gpu::binding_kind::sampler && !sampler)
      sampler = &slot;
    else
      return caors::unexpected{issue::incompatible};
  }
  if (!block || bool(image) != bool(sampler) ||
      (image && (image->group != block->group || sampler->group != block->group)))
    return caors::unexpected{issue::incompatible};
  std::vector<render::parameter_desc> parameters;
  std::vector<render::resource_parameter_desc> resources;
  std::vector<render::parameter_edit> edits;
  caors::guid image_id{}, sampler_id{};
  gpu::filter_mode mode{};
  for (auto& p : surface.definition->parameters) {
    auto name = p.name ? std::string_view(*p.name) : std::string_view{};
    auto it = surface.instance->overrides.find(p.id);
    auto value = it == surface.instance->overrides.end() ? &p.initial : &it->second;
    if (value->index() != p.initial.index())
      return caors::unexpected{issue::invalid_parameter};
    if (auto ref = std::get_if<asset::ref<texture>>(value)) {
      auto it = surface.textures.find(p.id);
      if (!image || image_id || it == surface.textures.end() || !it->second ||
          it->second.reference() != *ref)
        return caors::unexpected{issue::invalid_resource};
      image_id = p.id;
      resources.push_back({p.id, name, image->kind, {image->binding}});
    } else if (auto filter = std::get_if<sampler_filter>(value)) {
      if (!sampler || sampler_id ||
          (*filter != sampler_filter::nearest && *filter != sampler_filter::linear))
        return caors::unexpected{issue::invalid_resource};
      sampler_id = p.id;
      mode =
          *filter == sampler_filter::nearest ? gpu::filter_mode::nearest : gpu::filter_mode::linear;
      resources.push_back({p.id, name, sampler->kind, {sampler->binding}});
    } else {
      auto numeric = [](const material_value& v) -> render::parameter_value {
        if (auto f = std::get_if<float>(&v))
          return *f;
        return std::get<caors::vec4>(v);
      };
      parameters.push_back({p.id, name, p.field, numeric(p.initial)});
      if (it != surface.instance->overrides.end())
        edits.push_back({p.id, numeric(*value)});
    }
  }
  if (bool(image) != bool(image_id) || bool(sampler) != bool(sampler_id) ||
      bool(image) != bool(input.pixels) || surface.textures.size() != (image ? 1u : 0u))
    return caors::unexpected{issue::invalid_resource};
  auto family = surface.instance->base.id().string();
  auto layout = render::material_template::create(input.program, {.family = family,
                                                                  .binding = block->binding,
                                                                  .parameters = parameters,
                                                                  .resources = resources,
                                                                  .group = block->group});
  if (!layout)
    return caors::unexpected{layout.error()};
  material_request result(device, std::move(*layout));
  auto edited = result.instance_.edit(edits);
  if (!edited)
    return caors::unexpected{edited.error()};
  if (image) {
    auto& desc = *surface.textures.at(image_id);
    if (!desc.width || !desc.height || desc.width > 4096 || desc.height > 4096 ||
        input.pixels->view().size() != 4ull * desc.width * desc.height)
      return caors::unexpected{issue::invalid_resource};
    result.width_ = desc.width;
    result.height_ = desc.height;
    result.image_id_ = image_id;
    result.sampler_id_ = sampler_id;
    result.pixels_ = input.pixels;
    result.image_request_ =
        device.request_texture({desc.width, desc.height, 1, 1, gpu::texture_format::rgba8_unorm,
                                gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
    result.sampler_request_ = device.request_sampler({mode, mode});
  }
  return result;
}

std::optional<render::material_result<render::material>> material_request::poll() {
  if (finished_)
    return caors::unexpected{issue::stale};
  auto fail = [&](issue error) -> render::material_result<render::material> {
    finished_ = true;
    return caors::unexpected{error};
  };
  if (!pending_) {
    if (pixels_) {
      if (!image_) {
        auto item = image_request_.try_take();
        if (!item)
          return {};
        if (!*item)
          return fail(issue::allocation_failed);
        image_.emplace(std::move(**item));
        view_request_ = device_.request_texture_view(image_->ref());
      }
      if (!view_) {
        auto item = view_request_.try_take();
        if (!item)
          return {};
        if (!*item)
          return fail(issue::allocation_failed);
        view_.emplace(std::move(**item));
      }
      auto item = sampler_request_.try_take();
      if (!item)
        return {};
      if (!*item)
        return fail(issue::allocation_failed);
      sampler_.emplace(std::move(**item));
      // 按整行拆分，避免 RGBA8 展开后超过单批上传预算。同一队列保证上传先于绘制。
      const std::size_t stride = width_ * 4u;
      for (std::uint32_t y = 0; y < height_;) {
        auto upload = device_.create_upload_batch();
        if (!upload)
          return fail(issue::upload_failed);
        auto rows = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(height_ - y, upload->remaining().bytes / stride));
        if (!rows || !upload->upload_texture(image_->ref(), {0, 0, 0, y, width_, rows}, {},
                                             pixels_->view().subspan(y * stride, rows * stride)))
          return fail(issue::upload_failed);
        auto commands = std::move(*upload).finish();
        if (!commands ||
            device_.default_queue().submit(*commands).status != gpu::submit_status::accepted)
          return fail(issue::upload_failed);
        y += rows;
      }
      render::material_resources resources[] = {{image_id_, view_->ref()},
                                                {sampler_id_, sampler_->ref()}};
      auto edited = instance_.edit(device_, resources);
      if (!edited)
        return fail(edited.error());
    }
    auto next = instance_.prepare(device_);
    if (!next)
      return fail(next.error());
    pending_.emplace(std::move(*next));
  }
  auto result = instance_.try_publish(device_, *pending_);
  finished_ = result.has_value();
  return result;
}
}
