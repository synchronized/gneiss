// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_extract.h"
#include "service.h"
#include <gneiss/function/ecs/entity_store.h>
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
      {},
      {},
      {.resolution = 256, .cascade_count = 1, .distance = 3, .depth_bias = 0.004f},
      {}};
  static constexpr float triangle[]{-0.75f, -0.75f, 0, 0, 0,     1, 0.75f, -0.75f, 0,
                                    0,      0,      1, 0, 0.75f, 0, 0,     0,      1};
  service::mesh_resources resources;
  gneiss::ecs::entity_id observer, light, receiver, blocker;
  static constexpr auto shape_id = caors::guid::literal("4d411ad5-ef4f-4da0-a70d-d9d352c92578");
  static constexpr auto surface_id = caors::guid::literal("dec8574a-a324-498a-9cdc-3ca7b8a754af");
  void sample(gneiss::world& world) {
    auto frame_data = gneiss::extract::read(world, observer, light, {});
    CHECK(frame_data);
    auto& s = *frame_data;
    view.camera = {s.eye,
                   s.forward,
                   s.up,
                   s.projection.near_distance,
                   s.projection.far_distance,
                   s.projection.vertical_fov,
                   s.projection.orthographic_height};
    view.sun = {s.direction, s.light.lux, s.light.color};
  }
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
  bool poll(service& host, gneiss::world& world, gpu::device& device) {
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
    auto& ecs = world.entities();
    using namespace gneiss::extract;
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
      observer = ecs.create();
      light = ecs.create();
      receiver = ecs.create();
      blocker = ecs.create();
      caors::transform camera_pose;
      camera_pose.translation.z = 2;
      caors::transform pose;
      pose.scale = {0.45f, 0.45f, 1};
      pose.translation = {-0.55f, 0, 0.55f};
      CHECK(ecs.install(observer, camera_pose) && ecs.install(observer, camera{0.1f, 10, 1, 2}) &&
            ecs.install(light, sun{5}) && ecs.install(blocker, pose));
      CHECK(!read(world, observer, light, {&blocker, 1}));
      CHECK(ecs.propagate());
      CHECK(!read(world, observer, light, {&blocker, 1}));
      mesh_renderer refs{gneiss::asset::ref<gneiss::mesh>{shape_id},
                         gneiss::asset::ref<gneiss::material>{surface_id}};
      CHECK(ecs.install(receiver, refs) && ecs.install(blocker, refs) && ecs.propagate());
      sample(world);
      auto frozen = read(world, observer, light, {&blocker, 1});
      CHECK(frozen && frozen->meshes.front().source == blocker);
      gneiss::ecs::entity_id repeated[]{blocker, blocker};
      CHECK(!read(world, observer, light, repeated));
      CHECK(
          ecs.inspect<sun>(light, [&](const auto&) { CHECK(!read(world, observer, light, {})); }));
      auto base = read(world, observer, light, {&receiver, 1});
      CHECK(base);
      resources.meshes.emplace(shape_id, service::mesh_resources::geometry{*mesh, 1.1f});
      CHECK(!host.applied(world) && !host.begin_forward(world, view, *renderer));
      CHECK(host.attach(world));
      auto point = *host.applied(world);
      ++point.sequence;
      CHECK(!host.apply_meshes(world, point, base->meshes, {}, resources));
      resources.materials.emplace(surface_id, *material);
      CHECK(host.apply_meshes(world, point, base->meshes, {}, resources) &&
            !host.apply_meshes(world, point, base->meshes, {}, resources) &&
            host.applied(world) == point);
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
      CHECK(ecs.replace(*ecs.version<sun>(light), sun{0.01f}));
    } else if (frame == 2) {
      CHECK(pixel(32, 0) + 20 < bright);
      caors::transform moved;
      moved.translation = {0.75f, 0, 2};
      CHECK(ecs.replace(*ecs.version<caors::transform>(observer), moved));
      CHECK(!read(world, observer, light, {}));
      CHECK(ecs.replace(*ecs.version<sun>(light), sun{5}));
    } else if (frame == 3) {
      CHECK(pixel(32, 0) == pixel(32, 1) && pixel(8, 0) > pixel(8, 1) + 30);
      caors::transform moved, tilted;
      moved.translation.z = 2;
      tilted.rotation = glm::angleAxis(-0.78539816f, caors::vec3{0, 1, 0});
      CHECK(ecs.replace(*ecs.version<caors::transform>(observer), moved) &&
            ecs.install(light, tilted));
      CHECK(ecs.propagate());
      auto caster = read(world, observer, light, {&blocker, 1});
      CHECK(caster);
      auto point = *host.applied(world);
      ++point.sequence;
      CHECK(host.apply_meshes(world, point, caster->meshes, {}, resources));
    } else if (frame == 4) {
      shadowed = pixel(32, 0);
      auto snapshot = read(world, observer, light, {&blocker, 1});
      CHECK(snapshot && ecs.destroy(blocker));
      CHECK(!read(world, observer, light, {&blocker, 1}) &&
            snapshot->meshes.front().world[3].z == 0.55f);
      auto point = *host.applied(world);
      ++point.sequence;
      CHECK(!host.apply_meshes(world, point, snapshot->meshes, {&blocker, 1}, resources));
      CHECK(host.apply_meshes(world, point, {}, {&blocker, 1}, resources));
      CHECK(surface->set(render::standard_surface::base_color, caors::vec4{0, 1, 0, 1}));
      auto next = surface->prepare(device);
      CHECK(next);
      prepared.emplace(std::move(*next));
    } else if (frame == 5) {
      CHECK(pixel(32, 0) > shadowed + 20);
      auto next = surface->try_publish(device, *prepared);
      if (!next)
        return false;
      CHECK(*next);
      resources.materials.insert_or_assign(surface_id, **next);
      auto base = read(world, observer, light, {&receiver, 1});
      auto point = *host.applied(world);
      ++point.sequence;
      CHECK(base && !host.apply_meshes(world, point, {}, {&blocker, 1}, resources));
      CHECK(host.apply_meshes(world, point, base->meshes, {}, resources));
    } else {
      CHECK(pixel(32, 1) > pixel(32, 0) + 30);
      CHECK(host.release_view(world, view.id) && !host.release_view(world, view.id));
      CHECK(host.begin_forward(world, view, *renderer) && host.detach(world));
      CHECK(host.take_forward(world, view.id)->failed());
      std::puts("SHADER_OK=forward");
      return true;
    }
    download.reset();
    graph.reset();
    ++frame;
    CHECK(ecs.propagate());
    sample(world);
    CHECK(host.begin_forward(world, view, *renderer));
    return false;
  }
};
}
