// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "service.h"
#include <granit/standard/material/surface.h>

namespace shader_test {
namespace rg = granit::render_graph;
namespace render = granit::rendering;
namespace gpu = granit::gpu;
using service = gneiss::rendering::service;

struct read_color {
  render::key<rg::version> key;
  render::readiness prepare(const render::feature_input&) const { return render::readiness::ready; }
  bool build(const render::feature_input& input, render::blackboard&, rg::builder& graph) const {
    auto color = input.inputs.get(key);
    auto pass = graph.add_pass("test.forward");
    return color && pass && graph.read(*pass, *color) && graph.side_effect(*pass) &&
           graph.record(*pass, *color,
                        [](const auto& value, rg::recorder& r) { r.read_texture(value); });
  }
};

class forward_case {
  gpu::shader_library library;
  std::optional<render::environment_request> environment;
  std::optional<render::environment_map> map;
  std::optional<render::post_request> post;
  std::optional<render::forward_renderer> renderer;
  gpu::buffer_request vertices;
  std::optional<render::material_instance> surface;
  std::optional<render::prepared_material> prepared;
  std::optional<render::material> material;
  std::optional<rg::execution> graph;
  std::optional<gpu::readback> download;
  service::observation view{
      1,
      {64, 64},
      {.eye = {0, 0, 2}, .far_distance = 10, .orthographic_height = 2},
      {.lux = 5},
      {.resolution = 256, .cascade_count = 1, .distance = 3, .depth_bias = 0.004f},
      {}};
  static constexpr float triangle[]{-0.75f, -0.75f, 0, 0, 0,     1, 0.75f, -0.75f, 0,
                                    0,      0,      1, 0, 0.75f, 0, 0,     0,      1};
  render::change caster;
  int frame{}, bright{}, shadowed{};

public:
  explicit forward_case(gpu::device& device, std::span<const std::byte> bytes) {
    auto shaders = gpu::shader_library::load_archive(bytes);
    CHECK(shaders);
    library = *shaders;
    std::array<caors::vec3, 24> faces;
    faces.fill({1, 1, 1});
    auto baked = render::environment_asset::bake(2, faces, 16);
    CHECK(baked);
    environment.emplace(device, *baked);
    auto tone = render::post_request::begin(device, library, render::post_effect::tone_map,
                                            gpu::texture_format::rgba8_unorm);
    CHECK(tone);
    post.emplace(std::move(*tone));
    vertices = device.request_buffer(
        {sizeof(triangle), gpu::buffer_usage::vertex | gpu::buffer_usage::copy_dst});
    auto definition = render::standard_surface::create(
        library.find_program({"standard", "mesh_unlit", gpu::target_shader_format()}));
    CHECK(definition);
    surface.emplace(*definition);
    CHECK(surface->set(render::standard_surface::base_color, caors::vec4{1, 0, 0, 1}));
    auto candidate = surface->prepare(device);
    CHECK(candidate);
    prepared.emplace(std::move(*candidate));
  }
  bool poll(service& host, gneiss::world_runtime& world, gpu::device& device) {
    if (!map) {
      auto next = environment->try_take(device);
      if (!next)
        return false;
      CHECK(*next);
      map.emplace(**next);
    }
    if (!renderer) {
      auto tone = post->try_take(device);
      if (!tone)
        return false;
      CHECK(*tone);
      auto config = render::forward_renderer::create(device, library, **tone, {*map, 0.2f});
      CHECK(config);
      renderer.emplace(*config);
    }
    if (!material) {
      auto result = surface->try_publish(device, *prepared);
      if (!result)
        return false;
      CHECK(*result);
      material.emplace(**result);
    }
    if (!frame) {
      auto v = vertices.try_take();
      if (!v)
        return false;
      CHECK(*v);
      auto batch = device.create_upload_batch();
      CHECK(batch && batch->upload_buffer((**v).ref(), 0, std::as_bytes(std::span{triangle})));
      auto commands = std::move(*batch).finish();
      CHECK(commands &&
            device.default_queue().submit(*commands).status == gpu::submit_status::accepted);
      auto buffer = render::geometry_buffer::adopt(device, std::move(**v));
      CHECK(buffer);
      render::vertex_stream stream[]{{*buffer, 0, 24}};
      render::vertex_attribute attrs[]{{0, 0, 0, gpu::vertex_format::float3},
                                       {1, 0, 12, gpu::vertex_format::float3}};
      auto shape = render::geometry::create(device, 3, stream, attrs);
      CHECK(shape);
      render::primitive parts[]{{*shape, 0, 3, 0}};
      auto mesh = render::mesh::create(device, parts, 1);
      CHECK(mesh);
      render::change add{};
      add.value.bounds = caors::math::sphere{{0, 0, 0}, 1.1f};
      add.value.levels.push_back({0, *mesh});
      add.value.materials.push_back(*material);
      CHECK(!host.applied(world) && !host.begin_forward(world, view, *renderer));
      CHECK(host.attach(world));
      auto point = *host.applied(world);
      ++point.sequence;
      auto ids = host.apply(world, point, {&add, 1});
      CHECK(ids && ids->size() == 1 && !host.apply(world, point, {&add, 1}) &&
            host.applied(world) == point);
      // 斜射时小三角在中央投影，相机仍能直接看到后方接收面。
      caster = add;
      auto& model = caster.value.world;
      model[0][0] = model[1][1] = 0.45f;
      model[3][0] = -0.55f;
      model[3][2] = 0.55f;
      caster.value.bounds = caors::math::sphere{{-0.55f, 0, 0.55f}, 0.5f};
      auto wrong = view;
      wrong.camera.forward = {};
      CHECK(!host.begin_forward(world, wrong, *renderer));
      CHECK(host.begin_forward(world, view, *renderer));
      CHECK(!host.begin_forward(world, view, *renderer));
      frame = 1;
    }
    if (!graph) {
      auto next = host.take_forward(world, view.id);
      if (!next)
        return false;
      CHECK(*next && host.take_forward(world, view.id)->failed());
      auto& recipe = **next;
      recipe.definition.add(render::requirement::required,
                            [key = recipe.color](const auto&) { return read_color{key}; });
      auto pipeline = recipe.definition.instantiate(device);
      CHECK(pipeline);
      auto built = pipeline->build(device, {static_cast<std::uint64_t>(frame), 1, 1, 64, 64,
                                            gpu::texture_format::rgba16_float});
      CHECK(built);
      graph.emplace(std::move(built->plan));
      CHECK(graph->begin(device));
    }
    if (!download) {
      auto ready = graph->poll(device);
      CHECK(ready);
      if (!*ready)
        return false;
      auto result = graph->submit(device);
      CHECK(result && result->status == gpu::submit_status::accepted && result->download);
      download = std::move(result->download);
    }
    auto result = download->status();
    if (!result)
      return false;
    CHECK(*result);
    auto bytes = (**result).bytes.view();
    CHECK(bytes.size() == 64 * 64 * 4);
    auto pixel = [&](int x, int channel) {
      return std::to_integer<int>(bytes[(32 * 64 + x) * 4 + channel]);
    };
    if (frame == 1) {
      bright = pixel(32, 0);
      CHECK(bright > pixel(32, 1) + 30 && pixel(2, 1) > 0);
      view.sun.lux = 0.01f;
    } else if (frame == 2) {
      CHECK(pixel(32, 0) + 20 < bright);
      view.camera.eye.x = 0.75f;
      view.sun.lux = 5;
    } else if (frame == 3) {
      CHECK(pixel(32, 0) == pixel(32, 1) && pixel(8, 0) > pixel(8, 1) + 30);
      view.camera.eye.x = 0;
      view.sun.direction = {0.70710678f, 0, -0.70710678f};
      auto point = *host.applied(world);
      ++point.sequence;
      auto ids = host.apply(world, point, {&caster, 1});
      CHECK(ids && ids->size() == 1);
      caster = {render::operation::remove, ids->front(), {}};
    } else if (frame == 4) {
      shadowed = pixel(32, 0);
      auto point = *host.applied(world);
      ++point.sequence;
      CHECK(host.apply(world, point, {&caster, 1}));
    } else {
      CHECK(pixel(32, 0) > shadowed + 20);
      CHECK(host.release_view(world, view.id) && !host.release_view(world, view.id));
      CHECK(host.begin_forward(world, view, *renderer) && host.detach(world));
      CHECK(host.take_forward(world, view.id)->failed());
      std::puts("SHADER_OK=forward");
      return true;
    }
    download.reset();
    graph.reset();
    ++frame;
    CHECK(host.begin_forward(world, view, *renderer));
    return false;
  }
};
}
