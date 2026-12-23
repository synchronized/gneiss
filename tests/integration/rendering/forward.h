// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_extract.h"
#include "service.h"
#include "tinted.h"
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
  std::optional<service::mesh_upload> vertices;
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
  std::optional<service::mesh_level> detail;
  struct detail_sample {
    service::flat_mesh geometry;
    service::mesh_level replacement;
  };
  std::optional<caors::join_handle<detail_sample>> fine_read;
  std::optional<service::mesh_level> other_version;
  std::optional<service::mesh_upload> fine_upload;
  gneiss::ecs::entity_id observer, light, receiver, blocker;
  static constexpr auto shape_id = tinted::shape_id;
  static constexpr auto surface_id = tinted::surface_id;
  static_assert(tinted::standard_ids::base_color == render::standard_surface::base_color &&
                tinted::standard_ids::emission_metallic ==
                    render::standard_surface::emission_metallic &&
                tinted::standard_ids::surface_factors == render::standard_surface::surface_factors);
  struct loaded_assets {
    service::flat_mesh geometry;
    gneiss::rendering::material_watch watch;
    gneiss::asset::package_ref replacement;
  };
  std::optional<caors::join_handle<loaded_assets>> loading;
  std::optional<loaded_assets> loaded;
  std::optional<gneiss::rendering::material_slot> slot;
  bool publishing{};

  static caors::task<loaded_assets> load(gneiss::application& app) {
    using namespace gneiss;
    using bytes = std::span<const unsigned char>;
    auto open = [&](bytes manifest, caors::sha256_digest digest, std::array<bytes, 4> parts) {
      std::vector<io::file_handle> files;
      for (auto part : parts) {
        files.push_back(
            io::file_handle::memory(app.storage().state(), io::bytes::copy(std::as_bytes(part))));
      }
      return asset::package::open_set_async(io::bytes::copy(std::as_bytes(manifest)), digest,
                                            std::move(files));
    };
    auto red = co_await open(forward_red_manifest, forward_red_digest,
                             {forward_red_0, forward_red_1, forward_red_2, forward_red_3});
    auto green =
        co_await open(forward_green_manifest, forward_green_digest,
                      {forward_green_0, forward_green_1, forward_green_2, forward_green_3});
    auto& assets = app.project()->assets();
    CHECK(red && green && assets.install_package(*red));
    auto version = co_await assets.load_async(asset::ref<gneiss::mesh>{shape_id});
    CHECK(version);
    auto lods = co_await asset::load_lods(assets, *version, {});
    CHECK(lods && lods->select(0) == 2 && !service::prepare_flat_mesh(*lods, 1));
    auto geometry = service::prepare_flat_mesh(*lods, 2);
    CHECK(geometry && std::ranges::equal(geometry->vertices, triangle));
    lods->indices[2] = lods->indices[2]->slice(0, 8).value();
    CHECK(!service::prepare_flat_mesh(*lods, 2));
    auto handle = assets.acquire(asset::ref<gneiss::material>{surface_id});
    CHECK(handle);
    co_return loaded_assets{std::move(*geometry), {std::move(*handle), "surface"}, *green};
  }
  static caors::task<detail_sample> read_detail(gneiss::asset::manager& assets,
                                                service::mesh_level target) {
    std::bitset<15> demand;
    demand.set(target.index);
    auto lods = co_await gneiss::asset::load_lods(assets, target.version, demand);
    CHECK(lods && lods->select(0) == 0 && lods->select(1) == 2);
    auto fine = service::prepare_flat_mesh(*lods, target.index);
    CHECK(fine);
    auto current = co_await assets.load_async(target.version.reference(), target.version.profile());
    CHECK(current && current->revision() > target.version.revision());
    co_return detail_sample{std::move(*fine), {*current, target.index}};
  }
  void sync_receiver(service& host, gneiss::world& world) {
    auto base = gneiss::extract::read(world, observer, light, {&receiver, 1});
    auto point = *host.applied(world);
    ++point.sequence;
    CHECK(base && host.apply_meshes(world, point, base->meshes, {}, resources));
  }
  bool publish(gpu::device& device, gneiss::world& world, gneiss::asset::manager& assets) {
    if (loaded) {
      if (!publishing) {
        auto change = loaded->watch.poll(world, assets);
        CHECK(change);
        if (!*change)
          return false;
        CHECK((*change)->input && slot->update((*change)->publication, (*change)->input));
        publishing = true;
      }
      auto result = slot->poll();
      if (!result)
        return false;
      CHECK(*result && slot->current());
      material.emplace(slot->current()->binding);
      publishing = false;
    } else {
      auto result = surface->try_publish(device, *prepared);
      if (!result)
        return false;
      CHECK(*result);
      material.emplace(**result);
    }
    return true;
  }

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
  explicit forward_case(gpu::device& device, std::span<const std::byte> bytes,
                        gneiss::application& app, gneiss::world& world, service& host) {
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
    if (std::size(forward_red_manifest)) {
      auto task = world.spawn(load(app));
      CHECK(task);
      loading.emplace(std::move(*task));
      slot.emplace(host);
      return;
    }
    // 无宿主资产工具的独立 Shader 测试仍覆盖原有标准材质路径。
    vertices.emplace(host.upload({{std::begin(triangle), std::end(triangle)}, 1.1f}));
    auto definition = render::standard_surface::create(
        library.find_program({"standard", "mesh_unlit", gpu::target_shader_format()}));
    CHECK(definition);
    surface.emplace(*definition);
    CHECK(surface->set(render::standard_surface::base_color, caors::vec4{1, 0, 0, 1}));
    auto candidate = surface->prepare(device);
    CHECK(candidate);
    prepared.emplace(std::move(*candidate));
  }
  bool poll(service& host, gneiss::world& world, gpu::device& device,
            gneiss::asset::manager& assets) {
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
    if (loading) {
      if (!loading->ready())
        return false;
      loaded.emplace(std::move(*loading).get());
      loading.reset();
      vertices.emplace(host.upload(std::move(loaded->geometry)));
    }
    if (!material && !publish(device, world, assets))
      return false;
    auto& ecs = world.entities();
    using namespace gneiss::extract;
    if (!frame) {
      auto v = vertices->poll();
      if (!v)
        return false;
      CHECK(*v);
      auto consumed = vertices->poll();
      CHECK(consumed && !*consumed);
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
      if (loaded) {
        CHECK((**v).source && (**v).source->index == 2);
        CHECK(!resources.install(shape_id, **v, std::array{0.f, 2.f, 2.f}));
        CHECK(resources.install(shape_id, **v, std::array{0.f, 2.5f, 4.f}));
        CHECK(!resources.evict(*(**v).source) && !resources.refine(**v));
      } else {
        CHECK(resources.install(shape_id, std::move(**v), std::array{0.f}));
      }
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
      auto initial = host.begin_forward(world, view, *renderer);
      CHECK(initial && initial->size() == (loaded ? 1U : 0U));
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
      if (frame == 9) {
        // 旧图尚未提交。撤销驻留并更新场景，当前图仍须画出精细级。
        CHECK(resources.evict(*detail) && !resources.evict(*detail));
        sync_receiver(host, world);
      }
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
      if (loaded) {
        CHECK(assets.install_package(loaded->replacement));
      } else {
        CHECK(surface->set(render::standard_surface::base_color, caors::vec4{0, 1, 0, 1}));
        auto next = surface->prepare(device);
        CHECK(next);
        prepared.emplace(std::move(*next));
      }
    } else if (frame == 5) {
      CHECK(pixel(32, 0) > shadowed + 20);
      if (!publish(device, world, assets))
        return false;
      resources.materials.insert_or_assign(surface_id, *material);
      auto base = read(world, observer, light, {&receiver, 1});
      auto point = *host.applied(world);
      ++point.sequence;
      CHECK(base && !host.apply_meshes(world, point, {}, {&blocker, 1}, resources));
      CHECK(host.apply_meshes(world, point, base->meshes, {}, resources));
    } else if (frame == 6 && loaded) {
      CHECK(pixel(32, 1) > pixel(32, 0) + 30 && pixel(16, 0) == pixel(16, 1));
      if (!fine_upload) {
        if (!fine_read) {
          auto task = world.spawn(read_detail(assets, *detail));
          CHECK(task);
          fine_read.emplace(std::move(*task));
        }
        if (!fine_read->ready())
          return false;
        auto sample = std::move(*fine_read).get();
        other_version.emplace(std::move(sample.replacement));
        fine_upload.emplace(host.upload(std::move(sample.geometry)));
        fine_read.reset();
      }
      auto result = fine_upload->poll();
      if (!result)
        return false;
      CHECK(*result && resources.refine(std::move(**result)));
      // 换包后 GUID 相同，新版本的驱逐不能解除旧快照仍在使用的精细级。
      CHECK(!resources.evict(*other_version));
      other_version.reset();
      fine_upload.reset();
      sync_receiver(host, world);
    } else if (frame == 7 || frame == 8) {
      // 正交投影下只改变观察距离。中间级缺失时必须回退到粗级。
      if (frame == 7) {
        CHECK(pixel(16, 1) > pixel(16, 0) + 30);
      } else {
        CHECK(pixel(16, 0) == pixel(16, 1) && pixel(32, 1) > pixel(32, 0) + 30);
      }
      caors::transform pose;
      pose.translation.z = frame == 7 ? 3.f : 2.f;
      CHECK(ecs.replace(*ecs.version<caors::transform>(observer), pose));
    } else if (frame == 9) {
      CHECK(pixel(16, 1) > pixel(16, 0) + 30);
    } else {
      CHECK(pixel(32, 1) > pixel(32, 0) + 30);
      if (loaded) {
        CHECK(frame == 10 && pixel(16, 0) == pixel(16, 1));
        CHECK(resources.remove(shape_id) && !resources.remove(shape_id));
        detail.reset();
        std::puts("SHADER_OK=forward-lod");
        std::puts("SHADER_OK=forward-package");
      }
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
    auto feedback = host.begin_forward(world, view, *renderer);
    CHECK(feedback);
    if (loaded && frame != 7 && frame != 9) {
      CHECK(feedback->size() == 1 && feedback->front().index == (frame == 8 ? 1U : 0U));
      if (frame == 6) {
        detail.emplace(feedback->front());
      }
    } else {
      CHECK(feedback->empty());
    }
    return false;
  }
};
}
