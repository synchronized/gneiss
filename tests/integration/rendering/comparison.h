// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "shader.h"
#include "tinted.h"
#include <gneiss/resource/media/residency.h>
#include <granit/rendering/material.h>
#include <vector>

namespace shader_test {
namespace gpu = granit::gpu;
struct shader_pair {
  const char* name;
  gpu::shader_code vertex, fragment;
  bool material;
};
#include <shader_cases.h>

// 每轮只推进已经完成的请求。读回之后才复用同一离屏目标。
class comparison {
  std::size_t index{};
  gpu::shader_program program;
  struct cooked_assets {
    gpu::shader_program blue_program, tinted_program;
    gneiss::asset::material_residency surface;
    gneiss::asset::chunk pixels;
  };
  std::optional<cooked_assets> cooked_data;
  std::optional<caors::join_handle<cooked_assets>> pending;
  static caors::task<cooked_assets> open_asset(gneiss::application& app) {
    using namespace gneiss;
    constexpr auto id = caors::guid::literal("c0aafdbb-3c3c-4da4-a26b-ef0714b5a2ba");
    constexpr auto source = caors::guid::literal("0b2767e8-e70b-42ce-808a-e33812b50ab9");
    std::vector<io::file_handle> files;
    files.push_back(io::file_handle::memory(app.storage().state(),
                                            io::bytes::copy(std::as_bytes(std::span{blue}))));
    auto manifest = io::bytes::copy(std::as_bytes(std::span{blue_manifest}));
    auto package = co_await asset::package::open_set_async(manifest, blue_digest, std::move(files));
    auto& assets = app.project()->assets();
    CHECK(package && assets.install_package(*package));
    asset::ref<shader_archive> ref{id};
    auto wrong = co_await asset::load_shader_archive(assets, asset::ref<shader_archive>{source});
    CHECK(!wrong);
    auto block = co_await asset::load_shader_archive(assets, ref);
    CHECK(block);
    auto bytes = block->view();
    auto loaded = rendering::load_graphics_program(bytes, id);
    CHECK(loaded);
    CHECK(!rendering::load_graphics_program(bytes, source));
    std::vector<std::byte> copy(bytes.begin(), bytes.end());
    copy.back() ^= std::byte{1};
    CHECK(!rendering::load_graphics_program(copy, id));
    std::vector<io::file_handle> parts;
    for (std::span<const unsigned char> part :
         {std::span<const unsigned char>{tinted_0}, std::span<const unsigned char>{tinted_1},
          std::span<const unsigned char>{tinted_2}, std::span<const unsigned char>{tinted_3},
          std::span<const unsigned char>{tinted_4}, std::span<const unsigned char>{tinted_5}})
      parts.push_back(
          io::file_handle::memory(app.storage().state(), io::bytes::copy(std::as_bytes(part))));
    auto set = co_await asset::package::open_set_async(
        io::bytes::copy(std::as_bytes(std::span{tinted_manifest})), tinted_digest,
        std::move(parts));
    CHECK(set && assets.install_package(*set));
    auto inherited = co_await asset::load_material(assets, asset::ref<material>{tinted::inherited});
    CHECK(inherited && inherited->textures.at(tinted::albedo).reference().id() == tinted::green);
    CHECK(inherited->value(tinted::filter) == material_value{sampler_filter::linear});
    CHECK(!inherited->value(tinted::green));
    auto surface = co_await asset::load_material(assets, asset::ref<material>{tinted::surface});
    CHECK(surface && surface->instance.revision() == 2 && surface->definition.revision() == 2 &&
          surface->shader.revision() == 2);
    CHECK(!surface->instance.pinned_dependency(asset::ref<shader_archive>{tinted::base}, 0));
    CHECK(!surface->instance.pinned_dependency(surface->instance->base, 1));
    CHECK(!surface->instance.pinned_dependency(surface->definition->shader, 0));
    auto data = co_await assets.read_chunk_async(surface->shader, 1);
    CHECK(data);
    auto shader_id = surface->definition->shader.id();
    CHECK(!rendering::load_graphics_program(data->view(), shader_id, "unknown"));
    auto tinted_program =
        rendering::load_graphics_program(data->view(), shader_id, surface->definition->program);
    CHECK(tinted_program);
    auto& selected = surface->textures.at(tinted::albedo);
    CHECK(selected.reference().id() == tinted::pink && selected.revision() == 2);
    CHECK(surface->definition.pinned_dependency(asset::ref<texture>{tinted::green}, 0));
    auto pixels = co_await assets.read_chunk_async(selected, 1);
    CHECK(pixels);
    co_return cooked_assets{std::move(loaded), std::move(tinted_program), std::move(*surface),
                            std::move(*pixels)};
  }

  void load_asset(gpu::device& device) {
    cooked_data.emplace(std::move(*pending).get());
    program = std::move(cooked_data->blue_program);
    pending.reset();
    CHECK(program);
    CHECK(program->vertex->reflection.entries().front().bindings.empty());
    auto& fs = program->fragment->reflection.entries().front();
    CHECK(fs.bindings.size() == 1 && fs.members.size() == 2);
    auto& binding_info = fs.bindings.front();
    CHECK(binding_info.group == 0 && binding_info.binding == 0 &&
          binding_info.kind == gpu::binding_kind::uniform_buffer &&
          binding_info.visibility == gpu::shader_stage::fragment && binding_info.min_size == 48);
    for (auto& member : fs.members) {
      CHECK(member.group == 0 && member.binding == 0 && member.size == 16);
      CHECK((member.offset == 0 && member.count == 1) ||
            (member.offset == 16 && member.stride == 16 && member.count == 2));
    }
    vs_request = device.request_shader_module(program->vertex->code);
    fs_request = device.request_shader_module(program->fragment->code);
  }

  const gpu::shader_binding& slot_for(gpu::binding_kind kind) const {
    auto slots = program->fragment->reflection.entries().front().bindings;
    auto it = std::ranges::find(slots, kind, &gpu::shader_binding::kind);
    CHECK(it != slots.end());
    return *it;
  }
  gpu::texture_request image_request;
  gpu::texture_view_request view_request;
  gpu::sampler_request sampler_request;
  std::optional<gpu::texture> image;
  std::optional<gpu::texture_view> view;
  std::optional<gpu::sampler> sampler;

  caors::shared_byte_buffer pack_material() const {
    namespace render = granit::rendering;
    const auto& definition = *cooked_data->surface.definition;
    const auto& instance = *cooked_data->surface.instance;
    CHECK(instance.base.id() == tinted::base);
    std::vector<render::parameter_desc> parameters;
    std::vector<render::resource_parameter_desc> resources;
    auto convert = [](const gneiss::material_value& value) -> render::parameter_value {
      if (auto f = std::get_if<float>(&value))
        return *f;
      return std::get<caors::vec4>(value);
    };
    for (auto& p : definition.parameters) {
      CHECK(p.name);
      if (std::holds_alternative<gneiss::asset::ref<gneiss::texture>>(p.initial) ||
          std::holds_alternative<gneiss::sampler_filter>(p.initial)) {
        auto kind = std::holds_alternative<gneiss::sampler_filter>(p.initial)
                        ? gpu::binding_kind::sampler
                        : gpu::binding_kind::texture_2d;
        resources.push_back({p.id, *p.name, kind, {slot_for(kind).binding}});
      } else
        parameters.push_back({p.id, *p.name, p.field, convert(p.initial)});
    }
    auto family = instance.base.id().string();
    auto& block = slot_for(gpu::binding_kind::uniform_buffer);
    auto layout_result = render::material_template::create(program, {.family = family,
                                                                     .binding = block.binding,
                                                                     .parameters = parameters,
                                                                     .resources = resources,
                                                                     .group = block.group});
    CHECK(layout_result);
    render::material_instance material{std::move(*layout_result)};
    std::vector<render::parameter_edit> edits;
    for (auto& [id, value] : instance.overrides)
      if (std::holds_alternative<float>(value) || std::holds_alternative<caors::vec4>(value))
        edits.push_back({id, convert(value)});
    CHECK(material.edit(edits));
    auto packed = material.pack();
    CHECK(packed && packed->view().size() == 48);
    return std::move(*packed);
  }

  gpu::pipeline_layout_request layout_request;
  gpu::shader_module_request vs_request, fs_request;
  gpu::graphics_pipeline_request pipeline_request;
  std::optional<gpu::pipeline_layout> layout;
  std::optional<gpu::shader_module> vertex, fragment;
  std::optional<gpu::graphics_pipeline> pipeline;
  std::optional<gpu::readback> download;
  gpu::bind_group_layout_request group_layout_request;
  gpu::bind_group_request group_request;
  gpu::buffer_request buffer_request;
  std::optional<gpu::bind_group_layout> group_layout;
  std::optional<gpu::bind_group> group;
  std::optional<gpu::buffer> uniform;
  bool started{}, binding{}, compiling{};

  template <class T> static bool take(gpu::request<T>& request, std::optional<T>& target) {
    if (target)
      return true;
    auto result = request.try_take();
    if (!result)
      return false;
    CHECK(result->ok());
    target.emplace(std::move(*result).value());
    return true;
  }

public:
  void start(gneiss::application& app, gneiss::world_runtime& world) {
    if (std::size(blue)) {
      auto job = world.spawn(open_asset(app));
      CHECK(job);
      pending.emplace(std::move(*job));
    }
  }
  bool poll(gpu::device& device, gpu::texture_view_ref target) {
    const bool asset = index == std::size(pairs);
    const bool overridden = index == std::size(pairs) + 1;
    const shader_pair cooked{overridden ? "material-override" : "blue-asset", {}, {}, true};
    const auto& pair = asset || overridden ? cooked : pairs[index];
    const gpu::shader_binding slot{0, 0, gpu::binding_kind::uniform_buffer,
                                   gpu::shader_stage::fragment, 48};
    if (!started) {
      if (overridden) {
        program = std::move(cooked_data->tinted_program);
        CHECK(program);
        vs_request = device.request_shader_module(program->vertex->code);
        fs_request = device.request_shader_module(program->fragment->code);
      } else if (asset) {
        CHECK(pending);
        if (!pending->ready())
          return false;
        load_asset(device);
      } else {
        gpu::reflected_entry vs{"main", gpu::shader_stage::vertex, {}, {}};
        gpu::reflected_entry fs{"main", gpu::shader_stage::fragment, {}, {}};
        const gpu::shader_member members[] = {{"color", 0, 0, 0, 16, 16, 0, 1},
                                              {"weights", 0, 0, 16, 16, 16, 16, 2}};
        if (pair.material) {
          fs.bindings = {&slot, 1};
          fs.members = members;
        }
        auto a = gpu::shader_reflection::create({&vs, 1});
        auto b = gpu::shader_reflection::create({&fs, 1});
        CHECK(a.ok() && b.ok());
        gpu::shader_artifact artifacts[] = {{"triangle", pair.vertex, a.value()},
                                            {"red", pair.fragment, b.value()}};
        auto library = gpu::shader_library::load(artifacts);
        CHECK(library.ok());
        auto request = [&](std::string_view name) {
          auto* shader = library.value().find(name, gpu::target_shader_format());
          CHECK(shader);
          return device.request_shader_module(shader->code);
        };
        vs_request = request("triangle");
        fs_request = request("red");
      }
      if (pair.material) {
        gpu::binding_layout field{0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::fragment,
                                  48};
        std::vector<gpu::binding_layout> fields;
        if (overridden) {
          for (auto& info : program->fragment->reflection.entries().front().bindings)
            fields.push_back({info.binding, info.kind, info.visibility, info.min_size});
          auto& surface = cooked_data->surface;
          auto& desc = *surface.textures.at(tinted::albedo);
          image_request = device.request_texture(
              {desc.width, desc.height, 1, 1, gpu::texture_format::rgba8_unorm,
               gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
          auto filter = std::get<gneiss::sampler_filter>(surface.value(tinted::filter).value());
          auto mode = filter == gneiss::sampler_filter::nearest ? gpu::filter_mode::nearest
                                                                : gpu::filter_mode::linear;
          sampler_request = device.request_sampler({mode, mode});
        } else
          fields.push_back(field);
        group_layout_request = device.request_bind_group_layout(fields);
        buffer_request =
            device.request_buffer({48, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
      } else {
        layout_request = device.request_pipeline_layout({});
      }
      started = true;
    }
    if (pair.material) {
      if (!take(group_layout_request, group_layout) || !take(buffer_request, uniform))
        return false;
      if (overridden) {
        if (!image) {
          if (!take(image_request, image))
            return false;
          view_request = device.request_texture_view(image->ref());
        }
        if (!take(view_request, view) || !take(sampler_request, sampler))
          return false;
      }
      if (!binding) {
        auto ref = group_layout->ref();
        std::vector<gpu::binding> items;
        items.emplace_back(overridden ? slot_for(gpu::binding_kind::uniform_buffer).binding : 0u,
                           uniform->ref(), 0, 48);
        if (overridden) {
          items.emplace_back(slot_for(gpu::binding_kind::texture_2d).binding, view->ref());
          items.emplace_back(slot_for(gpu::binding_kind::sampler).binding, sampler->ref());
        }
        group_request = device.request_bind_group(ref, items);
        auto slots = program ? program->fragment->reflection.entries().front().bindings
                             : std::span{&slot, 1};
        layout_request = device.request_pipeline_layout({&ref, 1}, slots);
        binding = true;
      }
      if (!take(group_request, group))
        return false;
    }
    if (!take(vs_request, vertex) || !take(fs_request, fragment) || !take(layout_request, layout))
      return false;
    if (!compiling) {
      gpu::graphics_pipeline_desc desc{
          layout->ref(), {vertex->ref(), "main"}, {fragment->ref(), "main"}};
      if (program) {
        desc.vertex.name = program->vertex->reflection.entries().front().name;
        desc.fragment.name = program->fragment->reflection.entries().front().name;
      }
      pipeline_request = device.request_graphics_pipeline(desc);
      compiling = true;
    }
    if (!take(pipeline_request, pipeline))
      return false;
    if (!download) {
      if (overridden) {
        auto upload = device.create_upload_batch();
        auto& desc = *cooked_data->surface.textures.at(tinted::albedo);
        CHECK(upload && upload->upload_texture(image->ref(), {0, 0, 0, 0, desc.width, desc.height},
                                               {}, cooked_data->pixels.view()));
        auto commands = std::move(*upload).finish();
        CHECK(commands &&
              device.default_queue().submit(*commands).status == gpu::submit_status::accepted);
      }
      auto encoder = device.create_command_encoder();
      CHECK(encoder.ok());
      auto& e = encoder.value();
      if (overridden) {
        auto packed = pack_material();
        CHECK(e.upload_buffer(uniform->ref(), 0, packed.view()).ok());
      } else if (pair.material) {
        // 第二个权重控制颜色，归档样本为蓝色，对照样本为绿色。
        const float values[]{1, 1, 1, 1, 1, 0, 0, 1, 0, asset ? 0.f : 1.f, asset ? 1.f : 0.f, 1};
        CHECK(e.upload_buffer(uniform->ref(), 0, std::as_bytes(std::span{values})).ok());
      }
      CHECK(e.begin_render_pass(target, gpu::attachment_load::clear,
                                group ? group->ref() : gpu::bind_group_ref{}, {}, "Gneiss.Triangle")
                .ok());
      CHECK(e.draw(pipeline->ref(), 3).ok() && e.end_pass().ok() && e.read_texture(target).ok());
      auto commands = std::move(e).finish();
      CHECK(commands.ok());
      download = device.default_queue().submit(commands.value()).download;
      CHECK(download);
    }
    auto status = download->status();
    if (!status)
      return false;
    CHECK(status->ok());
    auto bytes = status->value().bytes.view();
    CHECK(bytes.size() == 64 * 64 * 4);
    std::size_t center = 4 * (32 * 64 + 32);
    CHECK(bytes[center] == (pair.material && !overridden ? std::byte{} : std::byte{255}) &&
          bytes[center + 1] ==
              (pair.material && !asset && !overridden ? std::byte{255} : std::byte{}) &&
          bytes[center + 2] == (asset || overridden ? std::byte{255} : std::byte{}) &&
          bytes[center + 3] == std::byte{255} && bytes.front() == std::byte{} &&
          bytes[1] == std::byte{} && bytes[2] == std::byte{});
    std::printf("SHADER_OK=%s\n", pair.name);
    download.reset();
    pipeline.reset();
    vertex.reset();
    fragment.reset();
    layout.reset();
    group.reset();
    sampler.reset();
    view.reset();
    image.reset();
    uniform.reset();
    group_layout.reset();
    started = binding = compiling = false;
    program = {};
    if (overridden)
      cooked_data.reset();
    return ++index == std::size(pairs) + (std::size(blue) ? 2u : 0u);
  }
};
}
