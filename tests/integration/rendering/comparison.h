// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_binding.h"
#include "shader.h"
#include "tinted.h"
#include <gneiss/resource/media/residency.h>
#include <granit/gpu/shader_library.h>
#include <granit/rendering/material.h>
#include <limits>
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
  using material_read = gneiss::asset::result<gneiss::rendering::material_input>;
  struct cooked_assets {
    gpu::shader_program blue_program;
    material_read inherited, failed, wrong_shader;
    gneiss::asset::snapshot<gneiss::material> prior;
    std::vector<material_read> sequence;
    gneiss::rendering::material_watch watch, delayed;
    gneiss::asset::package_ref replacement;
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
          std::span<const unsigned char>{tinted_4}, std::span<const unsigned char>{tinted_5},
          std::span<const unsigned char>{tinted_6}, std::span<const unsigned char>{tinted_7}})
      parts.push_back(
          io::file_handle::memory(app.storage().state(), io::bytes::copy(std::as_bytes(part))));
    auto set = co_await asset::package::open_set_async(
        io::bytes::copy(std::as_bytes(std::span{tinted_manifest})), tinted_digest,
        std::move(parts));
    CHECK(set && assets.install_package(*set));
    auto inherited = co_await asset::load_material(assets, asset::ref<material>{tinted::inherited});
    CHECK(inherited && inherited->textures.at(tinted::albedo).reference().id() == tinted::green);
    CHECK(inherited->value(tinted::filter) ==
          material_value{sampler_desc::uniform(sampler_filter::linear)});
    CHECK(!inherited->value(tinted::green));
    auto surface = co_await asset::load_material(assets, asset::ref<material>{tinted::surface});
    CHECK(surface && surface->instance.revision() == 2 && surface->definition.revision() == 2 &&
          surface->shaders.size() == 2 &&
          surface->shaders.at(tinted::other_shader).revision() == 2);
    CHECK(!surface->instance.pinned_dependency(asset::ref<shader_archive>{tinted::base}, 0));
    CHECK(!surface->instance.pinned_dependency(surface->instance->base, 1));
    CHECK(!surface->instance.pinned_dependency(surface->definition->shader, 0));
    auto data = co_await assets.read_chunk_async(surface->shaders.at(tinted::shader), 1);
    CHECK(data);
    auto shader_id = surface->definition->shader.id();
    CHECK(!rendering::load_graphics_program(data->view(), shader_id, "unknown"));
    auto& variant = surface->definition->passes[2];
    auto& fallback = surface->definition->passes[4];
    CHECK(variant.feature_parameters.size() == 1 && variant.selections.size() == 2);
    CHECK(variant.selections.at({0}) == fallback.selection);
    CHECK(fallback.features.size() == 1 && fallback.features.begin()->second == 0);
    CHECK(!variant.selections.at({1}).empty() && variant.selections.at({1}) != fallback.selection);
    CHECK(!rendering::load_graphics_program(data->view(), shader_id, "swap"));
    auto corrupt = variant.selections.at({1});
    corrupt.pop_back();
    CHECK(!rendering::load_graphics_program(data->view(), shader_id, "swap", corrupt));
    auto& selected = surface->textures.at(tinted::albedo);
    CHECK(selected.reference().id() == tinted::pink && selected.revision() == 2);
    CHECK(surface->definition.pinned_dependency(asset::ref<texture>{tinted::green}, 0));
    auto single = surface->definition->select("surface");
    CHECK(single.size() == 1 && surface->definition->select("sequence").empty());
    auto ordered = surface->definition->select("sequence", pass_selection::ordered);
    CHECK(ordered.size() == 6);
    auto invalid =
        co_await rendering::read_material(assets, *surface, surface->definition->passes.size());
    CHECK(!invalid);
    // 同一模板下默认纹理和实例覆盖都有效，但不能跨实例拼接固定依赖。
    auto mixed = *surface;
    mixed.textures.at(tinted::albedo) = inherited->textures.at(tinted::albedo);
    auto wrong_texture = co_await rendering::read_material(assets, mixed, single.front());
    CHECK(!wrong_texture && wrong_texture.error() == asset::error::decode);
    mixed.textures.erase(tinted::albedo);
    auto absent = co_await rendering::read_material(assets, mixed, single.front());
    CHECK(!absent && absent.error() == asset::error::decode);
    auto incompatible = *surface;
    auto used = surface->definition->shader_for(surface->definition->passes[single.front()]).id();
    for (const auto& [key, value] : surface->shaders)
      if (key != used)
        incompatible.shaders.at(used) = value;
    auto wrong_shader = co_await rendering::read_material(assets, incompatible, single.front());
    CHECK(!wrong_shader && wrong_shader.error() == asset::error::decode);
    std::vector<material_read> sequence;
    for (auto index : ordered) {
      auto input = co_await rendering::read_material(assets, *surface, index);
      CHECK(input);
      sequence.push_back(std::move(input));
    }
    auto defaults =
        co_await rendering::read_material(assets, std::move(*inherited), single.front());
    CHECK(defaults);
    auto other = assets.acquire(asset::ref<material>{tinted::shared});
    CHECK(other);
    std::vector<io::file_handle> updated;
    for (std::span<const unsigned char> part :
         {std::span<const unsigned char>{reload_0}, std::span<const unsigned char>{reload_1},
          std::span<const unsigned char>{reload_2}, std::span<const unsigned char>{reload_3},
          std::span<const unsigned char>{reload_4}, std::span<const unsigned char>{reload_5},
          std::span<const unsigned char>{reload_6}, std::span<const unsigned char>{reload_7}})
      updated.push_back(
          io::file_handle::memory(app.storage().state(), io::bytes::copy(std::as_bytes(part))));
    auto replacement = co_await asset::package::open_set_async(
        io::bytes::copy(std::as_bytes(std::span{reload_manifest})), reload_digest,
        std::move(updated));
    CHECK(replacement);
    co_return cooked_assets{std::move(loaded),
                            std::move(defaults),
                            std::move(wrong_texture),
                            std::move(wrong_shader),
                            surface->instance,
                            std::move(sequence),
                            {assets, *other, "surface"},
                            {assets, std::move(*other), "surface"},
                            *replacement};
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

  std::optional<gneiss::rendering::material_slot> slot_owner;
  enum class stage { original, mixed, edited, reloaded, external, cleared };
  stage step{stage::original};
  std::uint64_t latest_publication{};
  gpu::texture_request depth_request;
  gpu::texture_view_request depth_view_request;
  std::optional<gpu::texture> depth;
  std::optional<gpu::texture_view> depth_view;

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

  gpu::texture_request light_images[3];
  std::optional<gpu::texture> light_textures[3];
  std::optional<gneiss::rendering::lighting_request> light_request;
  std::optional<gneiss::rendering::lighting_binding> light_group;
  bool poll_lighting(gneiss::rendering::service& renderer, gpu::device& device,
                     gpu::texture_view_ref target) {
    using usage = gpu::texture_usage;
    using format = gpu::texture_format;
    if (!started) {
      constexpr auto id = caors::guid::literal("8b44234a-e967-4d8c-b35c-e9371961d4ca");
      program = gneiss::rendering::load_graphics_program(std::as_bytes(std::span{lighting}), id);
      CHECK(program);
      const gpu::texture_desc images[]{
          {1, 1, 2, 1, format::rgba8_unorm, usage::sampled | usage::copy_dst},
          {1, 1, 6, 1, format::rgba8_unorm, usage::sampled | usage::copy_dst, true},
          {1, 1, 1, 1, format::depth32_float, usage::render_attachment | usage::sampled}};
      for (unsigned i = 0; i < 3; ++i) {
        CHECK(device.check_texture(images[i]));
        light_images[i] = device.request_texture(images[i]);
      }
      vs_request = device.request_shader_module(program->vertex->code);
      fs_request = device.request_shader_module(program->fragment->code);
      started = true;
    }
    for (unsigned i = 0; i < 3; ++i)
      if (!take(light_images[i], light_textures[i]))
        return false;
    if (!light_request) {
      auto upload = device.create_upload_batch();
      CHECK(upload);
      for (unsigned i = 0; i < 8; ++i) {
        unsigned char value = i == 6 ? 128 : 0;
        const unsigned char color[]{static_cast<unsigned char>(i == 0 ? 255 : value),
                                    static_cast<unsigned char>(i == 1 ? 255 : value), 0, 255};
        CHECK(upload->upload_texture(light_textures[i < 2 ? 0 : 1]->ref(),
                                     {0, i < 2 ? i : i - 2, 0, 0, 1, 1}, {},
                                     std::as_bytes(std::span{color})));
      }
      auto commands = std::move(*upload).finish();
      CHECK(commands &&
            device.default_queue().submit(*commands).status == gpu::submit_status::accepted);
      auto request = renderer.prepare_lighting(program, light_textures[0]->ref(),
                                               light_textures[1]->ref(), light_textures[2]->ref());
      CHECK(request);
      light_request.emplace(std::move(*request));
    }
    if (!light_group) {
      auto result = light_request->poll();
      if (!result)
        return false;
      CHECK(*result && light_request->poll()->failed());
      light_group.emplace(std::move(**result));
      gpu::bind_group_layout_ref groups[]{light_group->layout.ref()};
      layout_request = device.request_pipeline_layout(groups);
    }
    if (!take(layout_request, layout) || !take(vs_request, vertex) || !take(fs_request, fragment))
      return false;
    if (!compiling) {
      pipeline_request = device.request_graphics_pipeline(
          {layout->ref(),
           {vertex->ref(), program->vertex->reflection.entries().front().name},
           {fragment->ref(), program->fragment->reflection.entries().front().name}});
      compiling = true;
    }
    if (!take(pipeline_request, pipeline))
      return false;
    if (!download) {
      auto encoder = device.create_command_encoder();
      CHECK(encoder && encoder->begin_depth_pass({light_group->views[2].ref(), {}, 0.5f}));
      CHECK(encoder->end_pass() &&
            encoder->begin_render_pass(target, {}, light_group->group.ref()));
      CHECK(encoder->draw(pipeline->ref(), 3) && encoder->end_pass() &&
            encoder->read_texture(target));
      auto draw = std::move(*encoder).finish();
      CHECK(draw);
      download = device.default_queue().submit(*draw).download;
      CHECK(download);
    }
    auto result = download->status();
    if (!result)
      return false;
    CHECK(result->ok());
    auto bytes = result->value().bytes.view();
    CHECK(bytes.size() == 64 * 64 * 4);
    // 左右选择不同数组层。+Z 环境面贡献 128，阴影测试通过时正入射高光再增加约 20。
    for (unsigned y : {16u, 48u})
      for (unsigned x : {16u, 48u}) {
        auto p = (64 * y + x) * 4;
        auto lit = std::to_integer<int>(bytes[p + (x < 32 ? 0 : 1)]);
        auto expected = y < 32 ? 148 : 128;
        CHECK(lit >= expected - 1 && lit <= expected + 1);
        CHECK(bytes[p + (x < 32 ? 1 : 0)] == std::byte{} && bytes[p + 2] == std::byte{} &&
              bytes[p + 3] == std::byte{255});
      }
    download.reset();
    pipeline.reset();
    vertex.reset();
    fragment.reset();
    layout.reset();
    light_group.reset();
    light_request.reset();
    for (auto& image : light_textures)
      image.reset();
    program = {};
    std::puts("SHADER_OK=lighting");
    return true;
  }

public:
  void start(gneiss::application& app, gneiss::world& world) {
    if (std::size(blue)) {
      auto job = world.spawn(open_asset(app));
      CHECK(job);
      pending.emplace(std::move(*job));
    }
  }
  bool poll(gneiss::world& world, gneiss::asset::manager& assets,
            gneiss::rendering::service& renderer, gpu::device& device,
            gpu::texture_view_ref target) {
    if (index == std::size(pairs) + 9)
      return poll_lighting(renderer, device, target);
    const bool asset = index == std::size(pairs);
    const bool inherited = index == std::size(pairs) + 1;
    const bool shared = index == std::size(pairs) + 2;
    const bool mixed = shared && step == stage::mixed;
    const bool external = shared && step == stage::external;
    const bool edited = shared && step == stage::edited;
    const bool local = shared && step == stage::reloaded;
    const bool cleared = step == stage::cleared;
    const bool green = inherited || (shared && step == stage::original);
    const bool swapped = index == std::size(pairs) + 4;
    const bool cross = index == std::size(pairs) + 5;
    const bool rejected = index == std::size(pairs) + 6;
    const bool blended = index == std::size(pairs) + 7;
    const bool last_pass = index == std::size(pairs) + 8;
    const bool first_depth = index == std::size(pairs) + 3;
    const bool sampled = index > std::size(pairs);
    const shader_pair cooked{rejected    ? "material-depth-rejected"
                             : blended   ? "material-alpha"
                             : cross     ? "material-cross"
                             : swapped   ? "material-swap"
                             : last_pass ? "material-repeat"
                             : mixed     ? "material-mixed"
                             : external  ? "material-external"
                             : edited    ? "material-edited"
                             : local     ? "material-local"
                             : shared    ? (cleared ? "material-reloaded" : "material-shared")
                             : inherited ? "material-inherited"
                             : sampled   ? "material-override"
                                         : "blue-asset",
                             {},
                             {},
                             true};
    const auto& pair = asset || sampled ? cooked : pairs[index];
    const gpu::shader_binding slot{0, 0, gpu::binding_kind::uniform_buffer,
                                   gpu::shader_stage::fragment, 48};
    if (!started) {
      if (shared) {
        auto change = cooked_data->watch.poll(render_tasks(world));
        CHECK(change);
        // 纯数值更新在首次轮询即交付，不再发起程序或纹理异步读取。
        if (edited || cleared)
          CHECK(*change);
        if (!*change)
          return false;
        CHECK((*change)->input);
        if (mixed || external || edited || cleared)
          CHECK(latest_publication == (*change)->publication);
        if (local)
          CHECK(latest_publication < (*change)->publication);
        latest_publication = (*change)->publication;
        // 第一次启动读取后故意不取结果，直到新包已发布，旧结果不得再交付。
        if (step == stage::original || local) {
          auto delayed = cooked_data->delayed.poll(render_tasks(world));
          CHECK(delayed && !*delayed);
        }
        if (step == stage::original)
          slot_owner.emplace(renderer);
        CHECK(slot_owner->update((*change)->sequence, (*change)->input));
        auto unchanged = cooked_data->watch.poll(render_tasks(world));
        CHECK(unchanged && !*unchanged);
      } else if (sampled) {
        if (first_depth) {
          auto latest = cooked_data->delayed.poll(render_tasks(world));
          CHECK(latest);
          if (!*latest)
            return false;
          CHECK((*latest)->input && (*latest)->publication == latest_publication);
        }
        auto& input = inherited ? cooked_data->inherited
                                : cooked_data->sequence.at(index - std::size(pairs) - 3);
        CHECK(input->texture_count() == (cross ? 1u : 2u));
        slot_owner.emplace(renderer);
        CHECK(!slot_owner->current() && !slot_owner->update(0, input));
        if (first_depth) {
          CHECK(slot_owner->update(3, cooked_data->inherited));
        }
        const std::uint64_t revision = first_depth ? 4 : 2;
        CHECK(slot_owner->update(revision, input));
        CHECK(!slot_owner->update(revision, cooked_data->failed));
        auto late = slot_owner->update(revision - 1, cooked_data->inherited);
        CHECK(!late && late.error() == granit::rendering::material_issue::stale);
        // 另一个请求先推进再放弃，不能取消其余使用者的上传或重复分配。
        auto sibling = renderer.prepare_material(*input);
        CHECK(sibling);
        auto early = sibling->poll();
        CHECK(!early || *early);
        auto counts = renderer.material_allocations();
        CHECK(counts.textures == (inherited ? 2u : 4u) && counts.samplers == (inherited ? 1u : 2u));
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
      if (pair.material && !sampled) {
        gpu::binding_layout field{0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::fragment,
                                  48};
        group_layout_request = device.request_bind_group_layout({&field, 1});
        buffer_request =
            device.request_buffer({48, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
      } else if (!pair.material) {
        layout_request = device.request_pipeline_layout({});
      }
      started = true;
    }
    if (sampled && !download && !program) {
      CHECK(bool(slot_owner->current()) == (shared && step != stage::original));
      auto result = slot_owner->poll();
      if (!result)
        return false;
      CHECK(*result);
      auto repeated = slot_owner->poll();
      CHECK(repeated && !*repeated &&
            repeated->error() == granit::rendering::material_issue::stale);
      const auto* active = slot_owner->current();
      CHECK(active);
      program = active->program;
      CHECK(program);
      vs_request = device.request_shader_module(program->vertex->code);
      fs_request = device.request_shader_module(program->fragment->code);
      if (last_pass) {
        // 新读取失败也必须淘汰之前的绿色候选，仍用上次成功的整套状态完成读回。
        CHECK(slot_owner->update(3, cooked_data->inherited));
        auto failed = slot_owner->update(4, cooked_data->failed);
        CHECK(!failed && failed.error() == granit::rendering::material_issue::invalid_resource);
        CHECK(!slot_owner->update(3, cooked_data->inherited));
        CHECK(slot_owner->update(5, cooked_data->inherited));
        auto invalid_shader = slot_owner->update(6, cooked_data->wrong_shader);
        CHECK(!invalid_shader &&
              invalid_shader.error() == granit::rendering::material_issue::invalid_resource);
        auto discarded = slot_owner->poll();
        CHECK(discarded && !*discarded && slot_owner->current() == active);
        // 清空后重新申请应产生新资源，旧发布结果仍须独立完成绘制。
        renderer.clear_material_cache();
        CHECK(renderer.prepare_material(*cooked_data->sequence.back()));
        auto counts = renderer.material_allocations();
        CHECK(counts.textures == 5 && counts.samplers == 4);
        renderer.clear_material_cache();
        cooked_data.reset();
      }
      if (first_depth)
        depth_request = device.request_texture({64, 64, 1, 1, gpu::texture_format::depth32_float,
                                                gpu::texture_usage::render_attachment});
      auto ref = active->binding.layout();
      layout_request = device.request_pipeline_layout(
          {&ref, 1}, program->fragment->reflection.entries().front().bindings);
    }
    if (pair.material && !sampled) {
      if (!take(group_layout_request, group_layout) || !take(buffer_request, uniform))
        return false;
      if (!binding) {
        auto ref = group_layout->ref();
        gpu::binding item{0, uniform->ref(), 0, 48};
        group_request = device.request_bind_group(ref, {&item, 1});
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
    const auto* published = slot_owner ? slot_owner->current() : nullptr;
    if (published && published->depth.compare != gpu::compare_mode::disabled) {
      if (!depth) {
        CHECK(first_depth);
        if (!take(depth_request, depth))
          return false;
        depth_view_request = device.request_texture_view(depth->ref());
      }
      if (!take(depth_view_request, depth_view))
        return false;
    }
    if (!compiling) {
      gpu::graphics_pipeline_desc desc{
          layout->ref(), {vertex->ref(), "main"}, {fragment->ref(), "main"}};
      if (program) {
        desc.vertex.name = program->vertex->reflection.entries().front().name;
        desc.fragment.name = program->fragment->reflection.entries().front().name;
      }
      if (published)
        published->configure(desc);
      pipeline_request = device.request_graphics_pipeline(desc);
      compiling = true;
    }
    if (!take(pipeline_request, pipeline))
      return false;
    if (!download) {
      auto encoder = device.create_command_encoder();
      CHECK(encoder.ok());
      auto& e = encoder.value();
      if (pair.material && !sampled) {
        // 第二个权重控制颜色，归档样本为蓝色，对照样本为绿色。
        const float values[]{1, 1, 1, 1, 1, 0, 0, 1, 0, asset ? 0.f : 1.f, asset ? 1.f : 0.f, 1};
        CHECK(e.upload_buffer(uniform->ref(), 0, std::as_bytes(std::span{values})).ok());
      }
      gpu::depth_attachment attachment{};
      if (depth_view)
        attachment = {depth_view->ref(),
                      first_depth ? gpu::attachment_load::clear : gpu::attachment_load::load, 1.f};
      auto load = (rejected || blended) ? gpu::attachment_load::load : gpu::attachment_load::clear;
      CHECK(e.begin_render_pass(target, load,
                                published ? published->binding.group()
                                : group   ? group->ref()
                                          : gpu::bind_group_ref{},
                                attachment, "Gneiss.Triangle")
                .ok());
      CHECK(e.draw(pipeline->ref(), 3).ok() && e.end_pass().ok() && e.read_texture(target).ok());
      auto commands = std::move(e).finish();
      CHECK(commands.ok());
      // 录制后即释放发布结果，最后一遍连缓存和输入也已释放。命令须独立保活到执行结束。
      if (!shared || cleared) {
        slot_owner.reset();
      }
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
    if (mixed) {
      // 粉黑贴图在 u=0.375 线性过滤后红色约 0.75，局部乘数将蓝色置零。
      auto red = std::to_integer<int>(bytes[center]);
      CHECK(red >= 190 && red <= 192 && bytes[center + 1] == std::byte{} &&
            bytes[center + 2] == std::byte{});
    } else if (edited || external) {
      CHECK(bytes[center] == std::byte{} && bytes[center + 2] == std::byte{} &&
            (bytes[center + 1] == std::byte{127} || bytes[center + 1] == std::byte{128}));
    } else if (blended) {
      // 半透明黄叠到保留的青色上。UNORM 舍入允许一个量化单位。
      auto half = [](std::byte b) { return b == std::byte{127} || b == std::byte{128}; };
      CHECK(half(bytes[center]) && bytes[center + 1] == std::byte{255} && half(bytes[center + 2]));
    } else {
      const bool cyan = cross || rejected;
      CHECK(bytes[center] == (pair.material && (!sampled || green || cyan || local)
                                  ? std::byte{}
                                  : std::byte{255}) &&
            bytes[center + 1] == (pair.material && !asset && (!sampled || green || swapped || cyan)
                                      ? std::byte{255}
                                      : std::byte{}) &&
            bytes[center + 2] ==
                (asset || (sampled && !green && !swapped) ? std::byte{255} : std::byte{}));
    }
    CHECK(bytes[center + 3] == std::byte{255} && bytes.front() == std::byte{} &&
          bytes[1] == std::byte{} && bytes[2] == std::byte{});
    std::printf("SHADER_OK=%s\n", pair.name);
    download.reset();
    pipeline.reset();
    vertex.reset();
    fragment.reset();
    layout.reset();
    group.reset();
    if (last_pass) {
      depth_view.reset();
      depth.reset();
    }
    uniform.reset();
    group_layout.reset();
    started = binding = compiling = false;
    program = {};
    using change = gneiss::rendering::material_watch::change;
    using image_ref = gneiss::asset::ref<gneiss::texture>;
    if (local) {
      // 基材质的两个参数都指向粉黑纹理，改用基材质当前输入之外的绿色纹理。
      auto& watch = cooked_data->watch;
      const change green_map[]{{tinted::albedo, image_ref{tinted::green}},
                               {tinted::tint, caors::vec4{0, 0, 0, 1}}};
      auto revision = watch.apply(green_map);
      CHECK(revision && *revision == 3);
      auto loading = watch.poll(render_tasks(world));
      CHECK(loading && !*loading);
      // 首次像素读取尚未交付时替换乘数。只允许新组合绘制，不能先交付黑色。
      const change latest[]{{tinted::tint, caors::vec4{0, 0.5f, 1, 1}}};
      auto updated = watch.apply(latest);
      CHECK(updated && *updated == 4);
      step = stage::external;
      return false;
    }
    if (external) {
      // 清除最后一项恢复新版材质的洋红色，不必再次换包。
      const change clear[]{{tinted::tint, {}}, {tinted::gain, {}}, {tinted::albedo, {}}};
      auto revision = cooked_data->watch.apply(clear);
      CHECK(revision && *revision == 5);
      step = stage::cleared;
      return false;
    }
    if (shared && step == stage::original) {
      auto& watch = cooked_data->watch;
      const change tint{tinted::tint, caors::vec4{0, 0.5f, 1, 1}};
      const change clear{tinted::tint, {}};
      const change duplicate[]{tint, clear};
      const change invalid[]{tint, {tinted::gain, 1.f}};
      const change nonfinite[]{{tinted::gain, caors::vec4{std::numeric_limits<float>::infinity()}}};
      CHECK(!watch.apply(nonfinite));
      CHECK(!watch.apply(duplicate) && !watch.apply(invalid));
      auto unchanged = watch.apply({&clear, 1});
      CHECK(unchanged && *unchanged == 0);
      const change missing[]{tint, {tinted::albedo, image_ref{tinted::mask}}};
      const change wrong[]{tint, {tinted::albedo, image_ref{tinted::shared}}};
      const change empty[]{tint, {tinted::albedo, image_ref{}}};
      auto bad_sampler = gneiss::sampler_desc::uniform(gneiss::sampler_filter::linear);
      bad_sampler.base_level_only = true;
      const change broken[]{tint, {tinted::filter, bad_sampler}};
      CHECK(!watch.apply(missing) && !watch.apply(wrong) && !watch.apply(empty) &&
            !watch.apply(broken));
      auto idle = watch.poll(render_tasks(world));
      CHECK(idle && !*idle);
      const change batch[]{
          {tinted::tint, caors::vec4{1, 1, 0, 1}},
          {tinted::albedo, image_ref{tinted::pink}},
          {tinted::filter, gneiss::sampler_desc::uniform(gneiss::sampler_filter::linear)}};
      auto revision = watch.apply(batch);
      auto repeated = watch.apply(batch);
      CHECK(revision && *revision == 1 && repeated && *repeated == 1);
      step = stage::mixed;
      return false;
    }
    if (mixed) {
      const change numeric[]{{tinted::tint, caors::vec4{0, 0.5f, 1, 1}},
                             {tinted::gain, caors::vec4{1}},
                             {tinted::albedo, {}},
                             {tinted::filter, {}}};
      auto revision = cooked_data->watch.apply(numeric);
      CHECK(revision && *revision == 2);
      step = stage::edited;
      return false;
    }
    if (edited) {
      // 新包改用洋红色贴图，保留当前槽的乘数后应只剩蓝色。
      CHECK(assets.install_package(cooked_data->replacement));
      auto prior = gneiss::asset::resolve_material(cooked_data->prior);
      CHECK(prior && prior->instance.revision() == 2 && prior->definition.revision() == 2 &&
            prior->textures.at(tinted::albedo).revision() == 2);
      step = stage::reloaded;
      return false;
    }
    return ++index == std::size(pairs) && !std::size(blue);
  }
};
}
