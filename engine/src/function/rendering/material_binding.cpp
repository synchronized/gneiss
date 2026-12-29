// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "service.h"
#include "shader.h"
#include <gneiss/resource/media/material_io.h>
#include <granit/gpu/texture_upload.h>
#include <granit/integrations/caors/standard_async.h>

namespace gneiss::rendering {
namespace gpu = granit::gpu;
namespace render = granit::rendering;
using issue = render::material_issue;

namespace {
template <class T> bool same_version(const asset::snapshot<T>& a, const asset::snapshot<T>& b) {
  return a && b && a.get() == b.get() && a.reference() == b.reference() &&
         a.profile() == b.profile() && a.revision() == b.revision() && a.attempt() == b.attempt();
}

// 只核对本遍实际消费的纹理，显式覆盖和继承值分别沿各自的固定依赖查找。
bool pinned_textures(const asset::material_residency& surface, const material_pass& pass) {
  for (const auto& parameter : surface.definition->parameters) {
    if (pass.path(parameter).empty())
      continue;
    const auto& overrides = surface.instance->overrides;
    const auto it = overrides.find(parameter.id);
    const bool inherited = it == overrides.end();
    auto image = std::get_if<asset::ref<texture>>(inherited ? &parameter.initial : &it->second);
    if (!image)
      continue;
    auto profile = surface.instance.profile();
    auto pinned = inherited ? surface.definition.pinned_dependency(*image, profile)
                            : surface.instance.pinned_dependency(*image, profile);
    auto found = surface.textures.find(parameter.id);
    if (!pinned || found == surface.textures.end() || !same_version(*pinned, found->second))
      return false;
  }
  return true;
}
}

caors::task<asset::result<material_input>> read_material(asset::manager& assets,
                                                         asset::material_residency surface,
                                                         std::size_t pass,
                                                         std::uint32_t first_mip) {
  if (!surface.definition || pass >= surface.definition->passes.size() || !surface.instance)
    co_return caors::unexpected{asset::error::decode};
  auto& selected = surface.definition->passes[pass];
  auto profile = surface.instance.profile();
  auto base = surface.instance.pinned_dependency(surface.instance->base, profile);
  if (!base || !same_version(*base, surface.definition) || !pinned_textures(surface, selected))
    co_return caors::unexpected{asset::error::decode};
  auto shader = surface.definition->shader_for(selected);
  auto it = surface.shaders.find(shader.id());
  auto archive = surface.definition.pinned_dependency(shader, profile);
  if (!archive || it == surface.shaders.end() || !same_version(*archive, it->second))
    co_return caors::unexpected{asset::error::decode};
  auto data = co_await assets.read_chunk_async(it->second, 1);
  if (!data)
    co_return caors::unexpected{data.error()};
  std::span<const std::byte> key = selected.selection;
  if (!selected.feature_parameters.empty()) {
    auto tuple = feature_tuple(*surface.definition, selected, surface.instance.get());
    if (!tuple)
      co_return caors::unexpected{asset::error::decode};
    auto found = selected.selections.find(*tuple);
    if (found == selected.selections.end())
      co_return caors::unexpected{asset::error::decode};
    key = found->second;
  } else if (selected.features.empty() != key.empty())
    co_return caors::unexpected{asset::error::decode};
  auto program = load_graphics_program(data->view(), shader.id(), selected.program, key);
  if (!program)
    co_return caors::unexpected{asset::error::decode};
  std::erase_if(surface.textures, [&](const auto& item) {
    auto param =
        std::ranges::find(surface.definition->parameters, item.first, &material_parameter::id);
    return param == surface.definition->parameters.end() || selected.path(*param).empty();
  });
  if (surface.textures.size() > 16)
    co_return caors::unexpected{asset::error::decode};
  std::map<caors::guid, asset::texture_residency> pixels;
  for (auto& [id, version] : surface.textures) {
    if (!version)
      co_return caors::unexpected{asset::error::decode};
    auto same = std::ranges::find_if(pixels, [&](const auto& pair) {
      return same_version(surface.textures.at(pair.first), version);
    });
    if (same != pixels.end()) {
      pixels.emplace(id, same->second);
      continue;
    }
    auto block =
        co_await asset::load_mips(assets, version, std::min(first_mip, version->levels - 1u));
    if (!block)
      co_return caors::unexpected{block.error()};
    // 材质整组发布。精细级失败时保留已有材质，不把降级结果缓存为完整版本。
    if (block->failure)
      co_return caors::unexpected{*block->failure};
    pixels.emplace(id, std::move(*block));
  }
  co_return material_input{std::move(surface), pass, std::move(program), std::move(pixels)};
}

namespace {
caors::task<asset::result<material_input>> read_usage(asset::manager& assets,
                                                      asset::snapshot<material> expected,
                                                      std::string usage, std::uint32_t first_mip) {
  auto surface = asset::resolve_material(expected);
  if (!surface) {
    co_return caors::unexpected{surface.error()};
  }
  auto passes = surface->definition->select(usage);
  if (passes.size() != 1) {
    co_return caors::unexpected{asset::error::decode};
  }
  co_return co_await read_material(assets, std::move(*surface), passes.front(), first_mip);
}
}

void material_watch::request_mip(std::uint32_t first) {
  if (first == first_mip_)
    return;
  first_mip_ = first;
  if (reading_)
    (void)reading_->request_cancel();
  reading_.reset();
  base_.reset();
  for (auto& [_, item] : images_) {
    if (item.reading)
      (void)item.reading->request_cancel();
    item.reading.reset();
    item.pixels.reset();
    item.failure.reset();
  }
  dirty_ = true;
}

void material_watch::sync(const asset::material_overrides& values) {
  const auto& handles = values.images();
  std::erase_if(images_, [&](const auto& entry) { return !handles.contains(entry.first); });
  for (const auto& [id, handle] : handles)
    images_.try_emplace(id, image{handle});
  local_ = values;
  dirty_ = true;
}

asset::result<std::uint64_t> material_watch::apply(std::span<const change> changes) {
  auto next = local_;
  auto changed = next.apply(assets_, source_, usage_, changes);
  if (!changed)
    return caors::unexpected{changed.error()};
  if (*changed) {
    if (revision_ == UINT64_MAX)
      return caors::unexpected{asset::error::bounds};
    sync(next);
    ++revision_;
  }
  return revision_;
}

asset::result<std::optional<material_update>> material_watch::poll(const task_admission& tasks) {
  using enum asset::error;
  if (source_.empty())
    return caors::unexpected{invalid};
  auto status = source_.status();
  if (!tasks.open || status.state == asset::phase::closed ||
      status.state == asset::phase::removed) {
    // 句柄退役后再无可交付的结果。读任务只持有固定输入，不借用观察者。
    reading_.reset();
    base_.reset();
    images_.clear();
    local_ = {};
    dirty_ = false;
    return caors::unexpected{status.state == asset::phase::removed ? removed : closed};
  }
  if (observed_ != status.publication)
    base_.reset();
  using result = asset::result<std::optional<material_update>>;
  const std::optional<material_update> waiting;
  auto deliver = [&](asset::result<material_input> input) -> result {
    if (sequence_ == UINT64_MAX)
      return caors::unexpected{bounds};
    dirty_ = false;
    return std::optional<material_update>{{observed_, ++sequence_, std::move(input)}};
  };
  if (reading_) {
    if (!reading_->ready())
      return waiting;
    auto input = std::move(*reading_).get();
    reading_.reset();
    if (observed_ == status.publication) {
      if (!input)
        return deliver(caors::unexpected{input.error()});
      base_.emplace(std::move(*input));
      dirty_ = true;
    }
  }
  if (!base_ && status.publication && (status.publication != observed_ || dirty_)) {
    auto snapshot = source_.try_snapshot();
    if (!snapshot)
      return caors::unexpected{stale};
    auto task = tasks.read_material(read_usage(assets_, *snapshot, usage_, first_mip_));
    if (!task)
      return caors::unexpected{busy};
    reading_.emplace(std::move(*task));
    observed_ = status.publication;
    return waiting;
  }
  if (!base_) {
    if (status.last_error)
      return caors::unexpected{status.last_error->reason};
    return waiting;
  }
  // 先核对整个集合，再读取任何一个未就绪的纹理，避免按参数顺序混合新旧版本。
  for (auto& [_, item] : images_) {
    auto state = item.handle.status();
    if (state.state == asset::phase::loading)
      return waiting;
    if (state.state != asset::phase::idle) {
      auto reason = state.last_error                       ? state.last_error->reason
                    : state.state == asset::phase::removed ? removed
                                                           : closed;
      if (dirty_ || item.failure != reason) {
        item.failure = reason;
        item.pixels.reset();
        item.reading.reset();
        return deliver(caors::unexpected{reason});
      }
      return waiting;
    }
    if (state.publication != item.publication || item.failure) {
      item.publication = state.publication;
      item.reading.reset();
      item.pixels.reset();
      item.failure.reset();
      dirty_ = true;
    }
  }
  if (!dirty_) {
    if (status.last_error && status.state == asset::phase::failed)
      return caors::unexpected{status.last_error->reason};
    return waiting;
  }
  const auto& definition = *base_->surface.definition;
  if (!asset::material_overrides::accepts(definition, definition.passes[base_->pass],
                                          local_.values()))
    return deliver(caors::unexpected{type_mismatch});
  // 局部纹理独立发布。只复用完全相同的快照，不修改基材质固定的依赖链。
  for (auto& [_, item] : images_) {
    if (!item.pixels && !item.reading) {
      auto version = item.handle.try_snapshot();
      if (!version)
        return caors::unexpected{stale};
      auto found = std::ranges::find_if(base_->pixels, [&](const auto& pair) {
        return same_version(pair.second.version, *version);
      });
      if (found != base_->pixels.end()) {
        item.pixels = found->second;
      } else {
        auto task = tasks.read_texture(
            asset::load_mips(assets_, *version, std::min(first_mip_, (*version)->levels - 1u)));
        if (!task)
          return caors::unexpected{busy};
        item.reading.emplace(std::move(*task));
        return waiting;
      }
    }
    if (item.reading) {
      if (!item.reading->ready())
        return waiting;
      auto data = std::move(*item.reading).get();
      item.reading.reset();
      if (!data || data->failure)
        return deliver(caors::unexpected{data ? *data->failure : data.error()});
      item.pixels.emplace(std::move(*data));
    }
  }
  auto input = *base_;
  input.local_ = local_.values();
  for (const auto& [id, value] : local_.values()) {
    if (auto ref = std::get_if<asset::ref<texture>>(&value)) {
      auto found = images_.find(ref->id());
      if (found == images_.end() || !found->second.pixels)
        return deliver(caors::unexpected{stale});
      const auto& pixels = *found->second.pixels;
      input.surface.textures.at(id) = pixels.version;
      input.pixels.at(id) = pixels;
    }
  }
  return deliver(std::move(input));
}

// 快照本身保活描述符，同一资产重新加载即使 GUID 相同也不能命中旧表示。
// 连续尾级映射到独立纹理，从设备第零级开始。缓存按采样色彩空间和首级隔离。
struct material_request::image_entry {
  gpu::texture_format format;
  std::uint32_t first;
  asset::snapshot<texture> version;
  std::optional<asset::texture_residency> pixels;
  // 请求借用像素，须在 pixels 释放前结束或析构。
  std::optional<gpu::texture_upload_request> request;
  gpu::texture_view_request view_request;
  std::optional<gpu::texture> image;
  std::optional<gpu::texture_view> view;
  std::optional<issue> failure;

  image_entry(gpu::device& device, asset::texture_residency data, gpu::texture_format f)
      : format(f), first(data.first), version(data.version), pixels(std::move(data)) {
    std::vector<gpu::borrowed_texture_upload_source> sources;
    if (first >= version->levels || version->levels > pixels->levels.size()) {
      failure = issue::upload_failed;
      return;
    }
    for (std::uint32_t mip = first; mip < version->levels; ++mip) {
      const auto& level = pixels->levels[mip];
      if (!level) {
        failure = issue::upload_failed;
        return;
      }
      sources.push_back({.mip = mip - first, .bytes = level->view()});
    }
    auto upload = gpu::texture_upload_request::begin_borrowed(
        device,
        {.width = std::max(1u, version->width >> first),
         .height = std::max(1u, version->height >> first),
         .mip_levels = version->levels - first,
         .format = format,
         .usage = gpu::texture_usage::sampled | gpu::texture_usage::copy_dst},
        sources);
    if (upload) {
      request.emplace(std::move(*upload));
    } else {
      failure = issue::upload_failed;
    }
  }
  std::size_t bytes() const {
    std::size_t total{};
    for (std::uint32_t i = first; i < version->levels; ++i)
      total += 4ull * std::max(1u, version->width >> i) * std::max(1u, version->height >> i);
    return total;
  }
  render::material_result<bool> poll(gpu::device& device) {
    if (failure)
      return caors::unexpected{*failure};
    if (view)
      return true;
    if (!image) {
      if (!request) {
        return caors::unexpected{failure.emplace(issue::upload_failed)};
      }
      auto item = request->try_take(device);
      if (!item)
        return false;
      request.reset();
      pixels.reset();
      if (!*item)
        return caors::unexpected{failure.emplace(issue::upload_failed)};
      image.emplace(std::move(**item));
      view_request = device.request_texture_view(image->ref());
    }
    auto item = view_request.try_take();
    if (!item)
      return false;
    if (!*item)
      return caors::unexpected{failure.emplace(issue::allocation_failed)};
    view.emplace(std::move(**item));
    return true;
  }
};
struct material_request::sampler_entry {
  gpu::sampler_request request;
  std::optional<gpu::sampler> sampler;
  bool failed{};
  static gpu::sampler_desc backend(const sampler_desc& d) {
    auto filter = [](sampler_filter f) {
      return f == sampler_filter::nearest ? gpu::filter_mode::nearest : gpu::filter_mode::linear;
    };
    auto address = [](sampler_address a) {
      if (a == sampler_address::repeat)
        return gpu::address_mode::repeat;
      if (a == sampler_address::mirror_repeat)
        return gpu::address_mode::mirror_repeat;
      return gpu::address_mode::clamp_to_edge;
    };
    gpu::sampler_desc result{filter(d.min_filter), filter(d.mag_filter), filter(d.mip_filter),
                             address(d.address_u), address(d.address_v)};
    // 保留正 LOD 以便缩小时仍使用 min_filter，同时最近级始终取基础级。
    if (d.base_level_only)
      result.max_lod = 0.25f;
    return result;
  }
  sampler_entry(gpu::device& device, const sampler_desc& mode)
      : request(device.request_sampler(backend(mode))) {}
  render::material_result<bool> poll() {
    if (failed)
      return caors::unexpected{issue::allocation_failed};
    if (sampler)
      return true;
    auto item = request.try_take();
    if (!item)
      return false;
    if (!*item) {
      failed = true;
      return caors::unexpected{issue::allocation_failed};
    }
    sampler.emplace(std::move(**item));
    return true;
  }
};

void service::clear_material_cache() {
  images_.clear();
  samplers_.clear();
  defaults_.reset();
}

caors::task<render::material_result<material_request>>
service::prepare_surface(material_input input, const gpu::shader_library& forward) {
  auto result = build_material(input, &forward);
  if (result && (result->state_ != material_state{} ||
                 !render::standard_surface::matches(result->instance_.definition())))
    co_return caors::unexpected{issue::incompatible};
  if (!result || result->instance_.definition().resource_parameters().size() ==
                     result->images_.size() + result->samplers_.size())
    co_return std::move(result);
  if (!defaults_) {
    auto created = co_await render::create_surface_defaults(device_);
    if (!created) {
      auto error = std::get_if<issue>(&created.error());
      co_return caors::unexpected{error ? *error : issue::allocation_failed};
    }
    ++allocations_.surface_defaults;
    if (!defaults_)
      defaults_ = std::make_shared<render::surface_default_resources>(std::move(*created));
  }
  // 即使服务清空缓存，候选也要保活默认资源直到发布。
  result->defaults_ = defaults_;
  co_return std::move(result);
}

render::material_result<material_request>
service::build_material(const material_input& input, const gpu::shader_library* forward) {
  auto& surface = input.surface;
  if (!surface.definition || !surface.instance || input.pass >= surface.definition->passes.size() ||
      surface.definition.reference() != surface.instance->base || !input.program ||
      !input.program->fragment || input.program->fragment->reflection.entries().size() != 1)
    return caors::unexpected{issue::invalid_definition};
  const gpu::shader_binding* block = nullptr;
  std::map<std::uint32_t, gpu::binding_kind> slots;
  auto bindings = input.program->fragment->reflection.entries().front().bindings;
  for (auto& slot : bindings) {
    if (slot.sampling != gpu::sampling_layout{})
      return caors::unexpected{issue::incompatible};
    if (slot.kind == gpu::binding_kind::uniform_buffer && !block)
      block = &slot;
    else if ((slot.kind != gpu::binding_kind::texture && slot.kind != gpu::binding_kind::sampler) ||
             !slots.emplace(slot.binding, slot.kind).second)
      return caors::unexpected{issue::incompatible};
  }
  if (!block || slots.contains(block->binding) ||
      std::ranges::any_of(bindings, [&](auto& slot) { return slot.group != block->group; }))
    return caors::unexpected{issue::incompatible};
  auto& pass = surface.definition->passes[input.pass];
  if (pass.state.raster.clamp != 0 && !device_.pipeline_limits().depth_bias_clamp)
    return caors::unexpected{issue::incompatible};
  if (!pass.state.valid())
    return caors::unexpected{issue::invalid_definition};
  auto& mapping = pass.bindings;
  // 旧产物缺少映射时，仅接受每类唯一的绑定。
  if (mapping.empty() && slots.size() > 2)
    return caors::unexpected{issue::incompatible};
  if (!mapping.empty() && mapping.size() != slots.size())
    return caors::unexpected{issue::incompatible};
  std::vector<render::parameter_desc> parameters;
  std::vector<render::resource_parameter_desc> resources;
  std::vector<render::parameter_edit> edits;
  std::map<caors::guid, sampler_desc> modes;
  auto override_for = [&](caors::guid id) -> const material_value* {
    if (auto local = input.local_.find(id); local != input.local_.end())
      return &local->second;
    const auto& values = surface.instance->overrides;
    auto entry = values.find(id);
    return entry == values.end() ? nullptr : &entry->second;
  };
  std::size_t image_count = 0;
  for (auto& p : surface.definition->parameters) {
    auto path = pass.path(p);
    if (path.empty())
      continue;
    auto name = p.name ? std::string_view(*p.name) : std::string_view{};
    auto selected = override_for(p.id);
    auto value = selected ? selected : &p.initial;
    if (value->index() != p.initial.index())
      return caors::unexpected{issue::invalid_parameter};
    auto ref = std::get_if<asset::ref<texture>>(value);
    auto filter = std::get_if<sampler_desc>(value);
    if (ref || filter) {
      auto kind = ref ? gpu::binding_kind::texture : gpu::binding_kind::sampler;
      auto slot = slots.end();
      if (mapping.empty()) {
        slot = std::ranges::find_if(slots, [&](auto& pair) { return pair.second == kind; });
      } else if (auto found = mapping.find(p.id); found != mapping.end()) {
        auto& pair = found->second;
        slot = slots.find(gpu::target_shader_format() == gpu::shader_format::spirv ? pair.spirv
                                                                                   : pair.wgsl);
      }
      if (slot == slots.end() || slot->second != kind)
        return caors::unexpected{issue::incompatible};
      resources.push_back({p.id, name, kind, {slot->first}});
      slots.erase(slot);
      if (ref) {
        auto image = surface.textures.find(p.id);
        auto pixels = input.pixels.find(p.id);
        if (image == surface.textures.end() || !image->second ||
            image->second.reference() != *ref || pixels == input.pixels.end())
          return caors::unexpected{issue::invalid_resource};
        auto& desc = *image->second;
        if (!desc.width || !desc.height || desc.width > 4096 || desc.height > 4096 ||
            pixels->second.first >= desc.levels || pixels->second.failure ||
            !same_version(pixels->second.version, image->second))
          return caors::unexpected{issue::invalid_resource};
        ++image_count;
      } else {
        if (!filter->valid())
          return caors::unexpected{issue::invalid_resource};
        modes.emplace(p.id, *filter);
      }
    } else {
      auto numeric = [](const material_value& v) -> render::parameter_value {
        if (auto f = std::get_if<float>(&v))
          return *f;
        return std::get<caors::vec4>(v);
      };
      parameters.push_back({p.id, name, path, numeric(p.initial)});
      if (selected)
        edits.push_back({p.id, numeric(*value)});
    }
  }
  if (!slots.empty() || (image_count == 0) != modes.empty() || image_count > 16 ||
      modes.size() > 16 || image_count != surface.textures.size() ||
      image_count != input.pixels.size())
    return caors::unexpected{issue::invalid_resource};
  const bool textured = forward && image_count;
  using standard = render::standard_surface;
  auto texture_format_for = [textured](caors::guid id) {
    return textured && (id == standard::base_color_map || id == standard::emission_map)
               ? gpu::texture_format::rgba8_unorm_srgb
               : gpu::texture_format::rgba8_unorm;
  };
  for (auto& [id, version] : surface.textures) {
    const auto format = texture_format_for(id);
    auto caps = device_.query_format(format);
    if (!caps || !caps->filterable ||
        !device_.check_texture({version->width, version->height, 1, version->levels, format,
                                gpu::texture_usage::sampled | gpu::texture_usage::copy_dst}))
      return caors::unexpected{issue::incompatible};
  }
  auto family = surface.instance->base.id().string();
  auto layout = render::material_template::create(input.program, {.family = family,
                                                                  .binding = block->binding,
                                                                  .parameters = parameters,
                                                                  .resources = resources,
                                                                  .group = block->group});
  if (!layout)
    return caors::unexpected{layout.error()};
  const auto alpha = surface.instance->alpha;
  const auto sides = surface.instance->sides;
  const auto& coordinates = surface.instance->coordinates;
  const bool special =
      alpha != surface_alpha::opaque || sides != surface_sides::unchanged || !coordinates.empty();
  if (special && (!forward || alpha > surface_alpha::blend || sides > surface_sides::double_sided ||
                  pass.state != material_state{}))
    return caors::unexpected{issue::incompatible};
  const bool standard_program = textured || special;
  if (standard_program) {
    // 独立归档验证作者入口。标准光照程序从组 1 取材质，按稳定参数身份移交值。
    const auto inputs = standard::select_inputs(
        render::surface_map_usage{surface.textures.contains(standard::base_color_map),
                                  surface.textures.contains(standard::metallic_roughness_map),
                                  surface.textures.contains(standard::normal_map),
                                  surface.textures.contains(standard::occlusion_map),
                                  surface.textures.contains(standard::emission_map)});
    const auto slots_expected =
        inputs == render::forward_inputs::basic      ? standard::description().resources
        : inputs == render::forward_inputs::textured ? standard::textured_description().resources
        : inputs == render::forward_inputs::mapped_no_normal
            ? standard::mapped_no_normal_description().resources
            : standard::mapped_description().resources;
    // 标准布局按贴图与采样器成对排列。只补整对省略的槽，拒绝错配和未知参数。
    if (parameters.size() != 3 || modes.size() != image_count)
      return caors::unexpected{issue::incompatible};
    std::size_t matched = 0;
    for (std::size_t i = 0; i < slots_expected.size(); i += 2) {
      bool present = surface.textures.contains(slots_expected[i].id);
      if (present != modes.contains(slots_expected[i + 1].id))
        return caors::unexpected{issue::incompatible};
      matched += present;
    }
    if (matched != image_count)
      return caors::unexpected{issue::incompatible};
    edits.clear();
    for (const auto& expected : standard::description().parameters) {
      auto field = std::ranges::find(parameters, expected.id, &render::parameter_desc::id);
      auto value = surface.value(expected.id);
      if (auto selected = override_for(expected.id))
        value = *selected;
      if (field == parameters.end() || field->member != expected.member || !value ||
          !std::holds_alternative<caors::vec4>(*value))
        return caors::unexpected{issue::incompatible};
      edits.push_back({expected.id, std::get<caors::vec4>(*value)});
    }
    if (!coordinates.empty()) {
      render::surface_uvs uv{};
      std::size_t assigned = 0;
      auto assign = [&](caors::guid id, render::surface_uv& slot) {
        const auto it = coordinates.find(id);
        if (it == coordinates.end())
          return true;
        const auto& src = it->second;
        if (src.set > 1 || !surface.textures.contains(id))
          return false;
        ++assigned;
        slot = {src.set ? render::surface_uv_set::uv1 : render::surface_uv_set::uv0, src.offset,
                src.scale, src.rotation};
        return true;
      };
      if (!assign(standard::base_color_map, uv.base_color) ||
          !assign(standard::metallic_roughness_map, uv.metallic_roughness) ||
          !assign(standard::normal_map, uv.normal) ||
          !assign(standard::occlusion_map, uv.occlusion) ||
          !assign(standard::emission_map, uv.emission) || assigned != coordinates.size())
        return caors::unexpected{issue::incompatible};
      // 保留已按作者参数身份解析的颜色与表面值，追加 Granit 生成的坐标参数。
      auto mapped = standard::mapped_edits(inputs, {}, uv);
      if (!mapped)
        return caors::unexpected{mapped.error()};
      for (const auto& edit : *mapped) {
        if (edit.id != standard::base_color && edit.id != standard::emission_metallic &&
            edit.id != standard::surface_factors)
          edits.push_back(edit);
      }
    }
    layout = standard::create(*forward, inputs);
    if (!layout)
      return caors::unexpected{layout.error()};
  }
  material_request result(device_, std::move(*layout));
  // 组 1 的实际光照程序由 Forward 按视图选择，不能配对独立的组 0 程序。
  if (alpha != surface_alpha::opaque) {
    auto mode = result.instance_.set_alpha_mode(
        alpha == surface_alpha::blend ? render::alpha_mode::blend : render::alpha_mode::mask);
    if (!mode)
      return caors::unexpected{mode.error()};
  }
  if (sides != surface_sides::unchanged) {
    auto mode = result.instance_.set_sidedness(sides == surface_sides::double_sided
                                                   ? render::surface_sidedness::double_sided
                                                   : render::surface_sidedness::single_sided);
    if (!mode)
      return caors::unexpected{mode.error()};
  }
  if (!standard_program)
    result.program_ = input.program;
  result.state_ = pass.state;
  auto edited = result.instance_.edit(edits);
  if (!edited)
    return caors::unexpected{edited.error()};
  for (auto& [id, version] : surface.textures) {
    const auto format = texture_format_for(id);
    auto& pixels = input.pixels.at(id);
    auto& selected = result.images_[id];
    // 移除另一精度的缓存引用。已提交的快照和并行候选独立保活。
    std::erase_if(images_, [&](auto& entry) {
      return entry->failure.has_value() ||
             (entry->format == format && entry->first != pixels.first &&
              same_version(entry->version, version));
    });
    auto found = std::ranges::find_if(images_, [&](auto& entry) {
      return entry->format == format && entry->first == pixels.first &&
             same_version(entry->version, version);
    });
    if (found != images_.end()) {
      selected = *found;
      images_.erase(found);
    } else {
      // 只限制缓存持有的引用。淘汰不会撤回正在使用的请求或绑定。
      selected = std::make_shared<material_request::image_entry>(device_, pixels, format);
      ++allocations_.textures;
      auto used = selected->bytes();
      constexpr std::size_t limit = 64u << 20;
      if (used > limit)
        continue;
      for (auto& entry : images_)
        used += entry->bytes();
      while (!images_.empty() && (images_.size() >= 64 || used > limit)) {
        used -= images_.front()->bytes();
        images_.erase(images_.begin());
      }
    }
    images_.push_back(selected);
  }
  for (auto& [id, mode] : modes) {
    auto& sampler_slot = samplers_[mode];
    if (!sampler_slot || sampler_slot->failed) {
      sampler_slot = std::make_shared<material_request::sampler_entry>(device_, mode);
      ++allocations_.samplers;
    }
    result.samplers_.emplace(id, sampler_slot);
  }
  return result;
}

std::optional<render::material_result<published_material>> material_request::poll() {
  if (finished_)
    return caors::unexpected{issue::stale};
  auto fail = [&](issue error) -> render::material_result<published_material> {
    finished_ = true;
    return caors::unexpected{error};
  };
  if (!pending_) {
    if (!images_.empty()) {
      std::vector<render::material_resources> resources;
      for (auto& [id, image] : images_) {
        auto ready = image->poll(device_);
        if (!ready)
          return fail(ready.error());
        if (!*ready)
          return {};
        resources.push_back({id, image->view->ref()});
      }
      for (auto& [id, sampler] : samplers_) {
        auto ready = sampler->poll();
        if (!ready)
          return fail(ready.error());
        if (!*ready)
          return {};
        resources.push_back({id, sampler->sampler->ref()});
      }
      auto edited = instance_.edit(device_, resources);
      if (!edited)
        return fail(edited.error());
    }
    auto next = defaults_ ? render::standard_surface::prepare(device_, instance_, defaults_->refs())
                          : instance_.prepare(device_);
    if (!next)
      return fail(next.error());
    pending_.emplace(std::move(*next));
  }
  auto result = instance_.try_publish(device_, *pending_);
  if (!result)
    return {};
  if (!*result)
    return fail(result->error());
  finished_ = true;
  // 以 AF05 的稳定编号索引，避免依赖后端枚举的数值。
  using compare = gpu::compare_mode;
  using blend = gpu::blend_mode;
  constexpr compare modes[]{compare::disabled,  compare::never,         compare::less,
                            compare::equal,     compare::less_equal,    compare::greater,
                            compare::not_equal, compare::greater_equal, compare::always};
  constexpr blend blends[]{blend::replace, blend::source_over, blend::premultiplied_over};
  constexpr gpu::cull_mode culling[]{gpu::cull_mode::none, gpu::cull_mode::front,
                                     gpu::cull_mode::back};
  auto& r = state_.raster;
  gpu::raster_state raster{culling[static_cast<std::size_t>(r.cull)],
                           r.front == front_winding::clockwise ? gpu::front_face::clockwise
                                                               : gpu::front_face::counter_clockwise,
                           {r.constant, r.slope, r.clamp}};
  std::size_t bytes{};
  for (const auto& [_, image] : images_)
    bytes += image->bytes();
  return published_material{std::move(program_),
                            std::move(**result),
                            {modes[static_cast<std::size_t>(state_.depth)], state_.write_depth},
                            blends[static_cast<std::size_t>(state_.blend)],
                            raster,
                            bytes};
}

render::material_result<void> material_slot::update(std::uint64_t revision,
                                                    const asset::result<material_input>& input) {
  if (preparing_ || revision <= latest_) {
    return caors::unexpected{issue::stale};
  }
  latest_ = revision;
  candidate_.reset();
  if (!input) {
    return caors::unexpected{issue::invalid_resource};
  }
  auto next = owner_.prepare_material(*input);
  if (!next) {
    return caors::unexpected{next.error()};
  }
  candidate_.emplace(std::move(*next));
  return {};
}

render::material_result<void> material_slot::update_surface(const task_admission& tasks,
                                                            material_update update,
                                                            const gpu::shader_library& library) {
  if (preparing_ || update.sequence <= latest_)
    return caors::unexpected{issue::stale};
  latest_ = update.sequence;
  candidate_.reset();
  if (!update.input)
    return caors::unexpected{issue::invalid_resource};
  auto task = tasks.prepare(owner_.prepare_surface(std::move(*update.input), library));
  if (!task)
    return caors::unexpected{issue::allocation_failed};
  preparing_.emplace(std::move(*task));
  return {};
}

void material_slot::retire(std::vector<preparation>& retired) {
  // 分配失败时退出路径仍能找到在途任务。
  if (preparing() && retired.size() == retired.capacity())
    retired.reserve(retired.size() * 2 + 1);
  if (auto task = discard(); task && !task->ready())
    retired.push_back(std::move(*task));
}

std::optional<render::material_result<void>>
material_slot::refresh_surface(const task_admission& tasks, material_watch& watch,
                               const gpu::shader_library& library,
                               std::vector<preparation>& retired, const accepts& compatible) {
  auto change = watch.poll(tasks);
  if (!change || *change || watch.refreshing())
    retire(retired);
  if (!change)
    return caors::unexpected{issue::invalid_resource};
  if (*change) {
    auto submitted = update_surface(tasks, std::move(**change), library);
    if (!submitted)
      return submitted;
  }
  if (!pending())
    return {};
  return poll(compatible);
}

std::optional<render::material_result<void>> material_slot::poll(const accepts& compatible) {
  if (preparing_) {
    if (!preparing_->ready())
      return {};
    auto request = std::move(*preparing_).get();
    preparing_.reset();
    if (!request)
      return caors::unexpected{request.error()};
    candidate_.emplace(std::move(*request));
  }
  if (!candidate_) {
    return caors::unexpected{issue::stale};
  }
  auto next = candidate_->poll();
  if (!next) {
    return {};
  }
  candidate_.reset();
  if (!*next) {
    return caors::unexpected{next->error()};
  }
  if (compatible && !compatible((**next).binding))
    return caors::unexpected{issue::incompatible};
  current_.emplace(std::move(**next));
  return render::material_result<void>{};
}
}
