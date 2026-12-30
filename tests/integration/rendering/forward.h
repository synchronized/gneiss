// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "render_binding.h"
#include "render_queue.h"
#include "skin_compare.h"
#include "tinted.h"
#include <chrono>
#include <cstdio>
#include <deque>
#include <gneiss/function/ecs/entity_store.h>
#include <gneiss/function/scene/mesh_renderer.h>
#include <granit/gpu/shader_library.h>
#include <granit/standard/material/surface.h>
#include <limits>

namespace shader_test {
namespace rg = granit::render_graph;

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
  skin_compare skin;
  float reference_radius{};
  gneiss::project_host& project;
  gneiss::render_bindings bindings;
  service::binding channel;
  std::optional<service::pick> center, background, removed_pick;
  bool reinstalled{};
  gpu::shader_library library;
  std::optional<render::environment_request> environment;
  std::optional<render::environment_map> map;
  std::optional<render::post_request> post;
  std::optional<render::forward_renderer> renderer;
  std::optional<service::mesh_upload> vertices;
  std::optional<service::mesh_upload> palette, skinned;
  std::optional<render::palette_batch_request> pose_upload;
  render::joint_palette pose_version;

  static service::flat_mesh palette_mesh() {
    // 两个图元共用顶点流。第一个取色于图集的一条线，第二个可以生成切线。
    float data[][10] = {{0, 0, 0, 0, 0, 0, 1, 1, 0.25f, 0.5f},
                        {1, 0, 0, 1, 0, 0, 1, 1, 0, 0},
                        {0, 1, 0, 1, 0, 0, 1, 1, 0, 0},
                        {0, 1, 0, 0, 1, 0, 1, 1, 0, 0}};
    std::uint32_t indices[]{0, 1, 2, 0, 1, 3, 3, 6};
    auto expand = [&] {
      return service::expand_mesh({4, 6}, std::as_bytes(std::span{data}),
                                  std::as_bytes(std::span{indices}), 0);
    };
    auto mesh = expand();
    CHECK(mesh && mesh->vertex_width == 14 && mesh->missing_tangents.size() == 2 &&
          mesh->missing_tangents[0] && !mesh->missing_tangents[1]);
    CHECK(mesh->vertices[4] > 0.7f && mesh->vertices[5] > 0.7f && mesh->vertices[12] == 0.25f &&
          mesh->vertices[13] == 0.5f);
    indices[2] = 1;
    CHECK(!expand());
    indices[2] = 4;
    CHECK(!expand());
    indices[2] = 2;
    data[2][3] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!expand());

    // UV 全相同也可以使用有效的作者切线，保留镜像方向。
    float supplied[][12] = {{0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, -1},
                            {1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, -1},
                            {0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, -1}};
    auto authored = service::expand_mesh({3, 3}, std::as_bytes(std::span{supplied}),
                                         std::as_bytes(std::span{indices}.first(3)), 0);
    CHECK(authored && authored->missing_tangents.empty() && authored->vertices[8] == 1 &&
          authored->vertices[11] == -1);
    return std::move(*mesh);
  }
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
  std::optional<caors::join_handle<gneiss::asset::result<gneiss::asset::snapshot<gneiss::mesh>>>>
      replacement;
  std::vector<service::mesh_level> demands;
  static constexpr std::uint64_t fine_bytes = 6 * 6 * sizeof(float);
  std::uint64_t uploaded{};
  gneiss::ecs::entity_id observer, light, receiver, blocker;
  static constexpr auto shape_id = tinted::shape_id;
  static constexpr auto surface_id = tinted::surface_id;
  static_assert(tinted::standard_ids::base_color == render::standard_surface::base_color &&
                tinted::standard_ids::emission_metallic ==
                    render::standard_surface::emission_metallic &&
                tinted::standard_ids::surface_factors == render::standard_surface::surface_factors);
  struct loaded_assets {
    service::flat_mesh geometry;
    gneiss::rendering::material_watch watch, local;
    gneiss::asset::package_ref replacement, mapped;
  };
  std::optional<caors::join_handle<loaded_assets>> loading;
  std::optional<loaded_assets> loaded;
  std::optional<gneiss::rendering::material_slot> slot;
  std::vector<gneiss::rendering::material_slot::preparation> draining;
  bool rejected_layout{};
  std::size_t coarse_bytes{};
  std::optional<gneiss::rendering::material_slot> stripe;
  std::optional<gneiss::rendering::material_slot::preparation> retired;
  std::optional<service::mesh_resources::target> target;
  gneiss::ecs::entity_id peer{};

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
    auto mapped = co_await open(forward_uv_manifest, forward_uv_digest,
                                {forward_uv_0, forward_uv_1, forward_uv_2, forward_uv_3});
    CHECK(red && green && mapped && assets.install_package(*red));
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
    co_return loaded_assets{std::move(*geometry),
                            {assets, *handle, "surface"},
                            {assets, std::move(*handle), "surface"},
                            *green,
                            *mapped};
  }
  void check_admission(service& host, gneiss::world& world, gneiss::asset::manager& assets) {
    auto step = [&](std::span<const service::mesh_level> input, service::mesh_budget limit) {
      auto progress = host.stream_meshes(render_tasks(world), assets, resources, input, limit);
      CHECK(!progress.failed && !progress.uploads && progress.changed.empty());
      return progress;
    };
    const auto& version = demands.front().version;
    auto positions = version.chunk_size(1);
    auto indices = version.chunk_size(2);
    CHECK(positions && indices && indices->decoded * 6 == fine_bytes);
    const auto bytes = positions->stored + indices->stored;
    // 两个视图的重复反馈只算一轮。中断后重新计时，持续两轮才允许读取。
    const service::mesh_budget delayed{2, 0, 2, bytes, 0, fine_bytes, 2};
    CHECK(!step(demands, delayed).reads);
    CHECK(!step({}, delayed).pending);
    CHECK(!step(demands, delayed).reads);
    auto start = step(demands, delayed);
    CHECK(start.reads == 1 && start.read_bytes == bytes && start.pending == 1);
    CHECK(step({}, delayed).cancelled == 1);
    CHECK(!step(demands, {2, 0, 2, bytes - 1}).reads);
    CHECK(!step(demands, {2, 0, 2, bytes, 0, fine_bytes - 1}).reads);

    // 次视图的重要度更高。预取即使权重更高也不能挤掉可见需求。
    const service::mesh_level prefetch{version, 1, service::mesh_priority::prefetch, 100};
    const service::mesh_level middle{version, 1, service::mesh_priority::visible, 1};
    const std::array competing{prefetch, demands.front(), middle, demands.back()};
    auto chosen = step(competing, {2, 0, 1});
    CHECK(chosen.reads == 1 && chosen.pending == 1 && chosen.read_bytes == bytes);
    auto retained = step(demands, {0, 0, 1});
    CHECK(retained.pending == 1 && !retained.cancelled);
  }
  void edit_receiver(service& host, gneiss::world& world, gneiss::asset::manager& assets) {
    auto& ecs = world.entities();
    peer = ecs.create();
    caors::transform pose;
    pose.translation = {0.65f, 0, 0};
    pose.scale = {0.4f, 0.4f, 1};
    auto current = gneiss::extract::read(world, observer, light, {&receiver, 1});
    CHECK(current);
    auto& item = current->meshes.front();
    auto point = *host.applied(channel);
    CHECK(!resources.slot(point, item, 1));
    CHECK(ecs.install(peer, pose) && ecs.install(peer, item.resources) && ecs.propagate());
    using change = gneiss::rendering::material_watch::change;
    const change red[]{{tinted::standard_ids::base_color, caors::vec4{0, 0, 0, 1}},
                       {tinted::standard_ids::emission_metallic, caors::vec4{4, 0, 0, 0}}};
    using renderer = gneiss::mesh_renderer;
    CHECK(!renderer::apply(ecs, assets, item.renderer, 1, red));
    auto changed = renderer::apply(ecs, assets, item.renderer, 0, red);
    CHECK(changed && *changed != item.renderer && !item.overrides);
    CHECK(ecs.inspect<renderer>(receiver, [&](const auto& component) {
      auto saved = gneiss::ecs::component_traits<renderer>::capture(component);
      CHECK(saved.geometry == item.resources.geometry && saved.surface == item.resources.surface &&
            saved.additional_surfaces == item.resources.additional_surfaces);
      CHECK(!renderer::apply(ecs, assets, *changed, 0, red));
    }));
    CHECK(!renderer::apply(ecs, assets, item.renderer, 0, red));
    auto repeated = renderer::apply(ecs, assets, *changed, 0, red);
    CHECK(repeated && *repeated == *changed);
    auto next = gneiss::extract::read(world, observer, light, {&receiver, 1});
    CHECK(next && next->meshes.front().overrides);
    target = resources.slot(point, next->meshes.front(), 0);
    CHECK(target && target->renderer == *changed);
    loaded->local.sync(next->meshes.front().overrides->at(0));
    auto update = loaded->local.poll(render_tasks(world));
    CHECK(update && *update && (*update)->input);
    auto previous = stripe->current();
    CHECK(previous && slot->current());
    // 先让旧蓝色输入进入准备，再用红色覆盖。旧任务完成也不得回写。
    auto sequence = (*update)->sequence;
    loaded->local.sync({});
    auto blue = loaded->local.poll(render_tasks(world));
    CHECK(blue && *blue && (*blue)->input && (*blue)->sequence > sequence);
    CHECK(stripe->update_surface(render_tasks(world), std::move(**blue), library));
    CHECK(stripe->pending() && stripe->current() == previous);
    retired = stripe->discard();
    CHECK(retired && !stripe->pending() && stripe->current() == previous);
    auto stale = stripe->update_surface(render_tasks(world), std::move(**update), library);
    CHECK(!stale && stale.error() == render::material_issue::stale);
    loaded->local.sync(next->meshes.front().overrides->at(0));
    CHECK(loaded->local.refreshing());
    auto red_input = loaded->local.poll(render_tasks(world));
    CHECK(red_input && *red_input && !loaded->local.refreshing());
    CHECK(stripe->update_surface(render_tasks(world), std::move(**red_input), library));
    CHECK(stripe->pending() && stripe->current() == previous);
  }
  void bind_receiver(service& host, gneiss::world& world, gneiss::asset::manager& assets,
                     const render::material& binding) {
    const std::array entities{receiver, peer};
    auto batch = gneiss::extract::read(world, observer, light, entities);
    CHECK(batch && target);
    auto point = *host.applied(channel);
    ++point.sequence;
    service::slot_binding local{*target, binding};
    auto apply = [&](std::span<const service::slot_binding> slots) {
      return host.apply_meshes(channel, point, batch->meshes, {}, resources, slots);
    };
    const std::array duplicate{local, local};
    CHECK(!apply(duplicate));
    ++local.target.installation;
    CHECK(!apply({&local, 1}));
    local.target = *target;
    ++local.target.epoch;
    CHECK(!apply({&local, 1}));
    local.target = *target;
    CHECK(apply({&local, 1}));
    auto unchanged = host.sync_meshes(channel, batch->meshes, resources, {&local, 1});
    CHECK(unchanged && *unchanged == 0 && host.applied(channel) == point);
    CHECK(!host.sync_meshes(channel, batch->meshes, resources, duplicate));
    // 清除最后一项后旧组件修订上的在途绑定失效，已提交的帧仍可使用旧值。
    const gneiss::mesh_renderer::change clear[]{{tinted::standard_ids::base_color, {}},
                                                {tinted::standard_ids::emission_metallic, {}}};
    CHECK(gneiss::mesh_renderer::apply(world.entities(), assets, target->renderer, 0, clear));
    CHECK(batch->meshes.front().overrides && !batch->meshes.back().overrides);
    batch = gneiss::extract::read(world, observer, light, entities);
    CHECK(batch && !batch->meshes.front().overrides);
    ++point.sequence;
    CHECK(!apply({&local, 1}));
  }
  void sync_receiver(service& host, gneiss::world& world) {
    auto base = gneiss::extract::read(world, observer, light, {&receiver, 1});
    auto point = *host.applied(channel);
    ++point.sequence;
    CHECK(base);
    if (peer) {
      CHECK(host.apply_meshes(channel, point, base->meshes, {}, resources));
      return;
    }
    // 已有基线重新接入时完整比较，覆盖仅资源驻留变化、ECS 无写入的帧。
    gneiss::extract::mesh_queue queue(world, channel, *host.applied(channel), {&receiver, 1});
    queue.invalidate_resources();
    CHECK(queue.capture(world, observer, light) && queue.front()->reconcile &&
          queue.apply(host, resources) && host.applied(channel) == point);
  }
  bool publish(gpu::device& device, gneiss::world& world) {
    if (loaded) {
      auto result = slot->refresh_surface(render_tasks(world), loaded->watch, library, draining);
      if (!result)
        return false;
      CHECK(*result && slot->current());
      material.emplace(slot->current()->binding);
      CHECK(!slot->refresh_surface(render_tasks(world), loaded->watch, library, draining));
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
                        gneiss::application& app, gneiss::world& world, service& host)
      : project(*app.project()), bindings(project, host) {
    palette.emplace(host.upload(palette_mesh()));
    // 退化 UV 隐藏切线时仍需保留关节数，不能切回静态着色器。
    service::flat_mesh skin_triangle;
    skin_triangle.vertex_width = 12;
    skin_triangle.radius = 1.1f;
    skin_triangle.ends = {3, 6};
    skin_triangle.missing_tangents = {true, false};
    for (int i = 0; i < 6; ++i) {
      auto first = triangle + 6 * (i % 3);
      skin_triangle.vertices.insert(skin_triangle.vertices.end(), first, first + 6);
      skin_triangle.vertices.insert(skin_triangle.vertices.end(), {0.f, 0.f, 1.f, 0.f, 0.f, 1.f});
    }
    skin_triangle.skin.resize(6, {{0, 1, 0, 0}, {0.25f, 0.75f, 0, 0}});
    skinned.emplace(host.upload(std::move(skin_triangle)));
    std::array matrices{caors::mat4{1.f}, caors::mat4{1.f}};
    matrices[1][3][3] = 0.f;
    CHECK(!render::palette_request::begin(device, matrices));
    const std::array<render::palette_matrices, 2> batch{std::span{matrices}.first(1), matrices};
    CHECK(!render::palette_batch_request::begin(device, batch));
    matrices[1][3][3] = 1.f;
    auto upload_pose = render::palette_batch_request::begin(device, batch);
    CHECK(upload_pose);
    pose_upload.emplace(std::move(*upload_pose));
    auto malformed = host.upload({{0.f, 0.f, 0.f, 0.f, 0.f, 1.f}, 1.f});
    auto rejected = malformed.poll();
    CHECK(rejected && !*rejected && rejected->error() == render::scene_issue::invalid_object);
    auto shaders = gpu::shader_library::load_archive(bytes);
    CHECK(shaders);
    library = *shaders;
    // 双目标样本必须用当前编译器重新生成。旧归档只含纯色程序，不能充当贴图模板。
    for (auto input : {render::forward_inputs::textured, render::forward_inputs::mapped_no_normal,
                       render::forward_inputs::mapped}) {
      auto definition = render::standard_surface::create(library, input);
      CHECK(definition && render::standard_surface::matches(*definition));
      CHECK(definition->group_index() == 1);
      CHECK(definition->resource_parameters().size() ==
            (input == render::forward_inputs::textured           ? 2u
             : input == render::forward_inputs::mapped_no_normal ? 8u
                                                                 : 10u));
    }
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
    auto definition = render::standard_surface::create(library, render::forward_inputs::basic);
    CHECK(definition);
    surface.emplace(*definition);
    CHECK(surface->set(render::standard_surface::base_color, caors::vec4{1, 0, 0, 1}));
    auto candidate = surface->prepare(device);
    CHECK(candidate);
    prepared.emplace(std::move(*candidate));
  }
  bool poll(service& host, gneiss::world& world, gpu::device& device,
            gneiss::asset::manager& assets) {
    if (pose_upload) {
      auto ready = pose_upload->try_take(device);
      if (!ready)
        return false;
      CHECK(*ready && (**ready).size() == 2);
      CHECK((**ready)[0].size() == 1 && (**ready)[1].size() == 2);
      pose_version = std::move((**ready)[1]);
      pose_upload.reset();
    }
    if (skinned) {
      auto ready = skinned->poll();
      if (!ready)
        return false;
      CHECK(*ready);
      auto parts = (**ready).value.primitives();
      CHECK(parts.size() == 2);
      for (const auto& part : parts)
        CHECK(part.source.required_joints() == pose_version.size());
      CHECK(render::check_forward_layout(parts[0].source, render::forward_inputs::mapped) ==
            render::forward_layout_issue::missing_tangent);
      CHECK(render::check_forward_layout(parts[1].source, render::forward_inputs::mapped) ==
            render::forward_layout_issue::none);
      skinned.reset();
    }
    if (palette) {
      auto result = palette->poll();
      if (!result)
        return false;
      CHECK(*result);
      auto parts = (**result).value.primitives();
      using inputs = render::forward_inputs;
      using issue = render::forward_layout_issue;
      CHECK(parts.size() == 2);
      for (auto mode : {inputs::basic, inputs::textured, inputs::mapped_no_normal})
        CHECK(render::check_forward_layout(parts[0].source, mode) == issue::none);
      CHECK(render::check_forward_layout(parts[0].source, inputs::mapped) ==
            issue::missing_tangent);
      CHECK(render::check_forward_layout(parts[1].source, inputs::mapped) == issue::none);
      palette.reset();
    }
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
    if (!material && !publish(device, world))
      return false;
    auto& ecs = world.entities();
    using namespace gneiss::extract;
    if (!frame) {
      auto v = vertices->poll();
      if (!v)
        return false;
      CHECK(*v);
      reference_radius = (**v).radius;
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
      gneiss::mesh_renderer_description refs{gneiss::asset::ref<gneiss::mesh>{shape_id},
                                             gneiss::asset::ref<gneiss::material>{surface_id}};
      if (loaded) {
        auto geometry = assets.acquire(refs.geometry);
        auto color = assets.acquire(refs.surface);
        CHECK(geometry && color && ecs.install(receiver, gneiss::mesh_renderer{*geometry, *color}));
      } else {
        CHECK(ecs.install(receiver, refs));
      }
      CHECK(ecs.install(blocker, refs) && ecs.propagate());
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
        CHECK(resources.install(shape_id, **v, std::array{0.f}));
      }
      CHECK(!host.applied(channel) && !host.begin_forward(channel, view, *renderer));
      channel = bindings.attach(world);
      CHECK(channel);
      auto point = *host.applied(channel);
      gneiss::extract::mesh_queue queue(world, channel, point, {&receiver, 1}, 512, 4096);
      auto capture = [&] { return queue.capture(world, observer, light); };
      auto apply = [&] {
        if (!queue.apply(host, resources))
          return false;
        point = *host.applied(channel);
        return true;
      };
      CHECK(capture());
      queue.select(receiver, false);
      CHECK(capture());
      queue.select(receiver, true);
      CHECK(!capture());
      CHECK(!apply() && queue.front()->frame == 1 && host.applied(channel) == point);
      CHECK(!host.sync_meshes(channel, base->meshes, resources));
      resources.materials.emplace(surface_id, *material);
      if (!loaded) {
        // 同一实体的变形不得跨网格安装代提交，失败不推进同步点。
        auto source = resources.slot(point, base->meshes.front(), 0);
        CHECK(source);
        ++source->installation;
        resources.deformed.emplace(
            receiver, service::mesh_resources::deformation{*source, pose_version, 1.f});
        CHECK(!host.sync_meshes(channel, base->meshes, resources) &&
              host.applied(channel) == point);
        resources.deformed.clear();
      }
      CHECK(apply() && capture());
      CHECK(!host.apply_meshes(channel, point, base->meshes, {}, resources));
      CHECK(queue.front()->frame == 2 && apply() && host.publish(channel)->objects().empty());
      CHECK(queue.front()->frame == 3 && apply() && !queue.front());
      CHECK(point.sequence == 3 && host.publish(channel)->objects().size() == 1);
      CHECK(capture() && !queue.front()->scanned && apply() && point.sequence == 3);
      queue.invalidate_resources();
      CHECK(capture() && queue.front()->scanned == 1 && apply() && point.sequence == 3);
      // 用同一批实体的完整提取结果反查服务基线。完整比较应始终无需补交。
      {
        using clock = std::chrono::steady_clock;
        using description = gneiss::mesh_renderer_description;
        std::vector<gneiss::ecs::entity_id> all{receiver};
        auto parent = ecs.create();
        CHECK(ecs.install(parent, caors::transform{}));
        for (int i = 0; i < 128; ++i) {
          auto entity = ecs.create();
          CHECK(ecs.install(entity, refs));
          if (i < 4)
            CHECK(ecs.reparent(entity, parent));
          queue.select(entity, true);
          all.push_back(entity);
        }
        CHECK(ecs.propagate());
        auto compare = [&](std::size_t scanned, std::size_t structure) {
          auto start = clock::now();
          CHECK(capture());
          auto captured = clock::now();
          const auto& packet = *queue.front();
          auto submitted = packet.values.meshes.size() + packet.removed.size();
          CHECK(packet.scanned == scanned && packet.structure.size() == structure);
          if (scanned == 128 && all.size() == 129)
            CHECK(packet.bytes() > 4096 && !capture());
          auto bytes = packet.bytes();
          CHECK(apply());
          auto before = clock::now();
          auto full = read(world, observer, light, all);
          auto after = clock::now();
          CHECK(full);
          auto extra = host.sync_meshes(channel, full->meshes, resources);
          CHECK(extra && !*extra && host.applied(channel) == point);
          auto us = [](auto elapsed) {
            return std::chrono::duration<double, std::micro>(elapsed).count();
          };
          std::printf(
              "mesh full=%zu scanned=%zu submitted=%zu bytes=%zu capture_us=%.2f full_us=%.2f\n",
              all.size(), scanned, submitted, bytes, us(captured - start), us(after - before));
        };
        compare(128, 256);
        compare(0, 0);
        caors::transform offset;
        offset.translation.x = 1.f;
        CHECK(ecs.replace(*ecs.version<caors::transform>(parent), offset) && !capture());
        CHECK(ecs.propagate());
        compare(4, 0);
        auto leaf = all.back();
        CHECK(ecs.replace(*ecs.version<description>(leaf), refs));
        CHECK(ecs.replace(*ecs.version<description>(leaf), refs));
        compare(1, 0);
        CHECK(ecs.remove<description>(leaf) && ecs.install(leaf, refs));
        compare(1, 2);
        auto previous = point;
        for (int i = 0; i < 513; ++i)
          CHECK(ecs.replace(*ecs.version<description>(leaf), refs));
        compare(all.size(), 0);
        CHECK(point.epoch > previous.epoch && !point.sequence);
        CHECK(capture() && host.restore_meshes(channel, base->meshes, resources));
        CHECK(!apply() && !queue.front());
        compare(all.size(), 0);
        while (all.size() > 1) {
          CHECK(ecs.destroy(all.back()));
          all.pop_back();
        }
        CHECK(ecs.destroy(parent));
        compare(128, 128);
      }
      queue.close();
      CHECK(!capture());
      auto sync = [&](const auto& poses, std::size_t count) {
        auto result = host.sync_meshes(channel, poses, resources);
        if (count)
          ++point.sequence;
        CHECK(result && *result == count && host.applied(channel) == point);
      };
      // 两个读者分别保留不同基线。第三次应用成功后，快照背压不能让创建命令重放。
      {
        auto published = host.publish(channel);
        CHECK(published);
        std::optional<render::snapshot> first{std::move(*published)};
        CHECK(first && first->objects().size() == 1 && first->applied() == point);
        auto original = first->objects().front().id;
        auto shifted = base->meshes;
        shifted.front().world[3].x += 1.f;
        sync(shifted, 1);
        auto second = host.publish(channel);
        CHECK(second && second->applied() == point && second->objects().front().id == original);
        CHECK(host.publish(channel)->revision() == second->revision());
        ++shifted.front().renderer.instance;
        sync(shifted, 2);
        auto blocked = host.publish(channel);
        CHECK(!blocked && blocked.error() == render::scene_issue::capacity);
        auto waiting = host.begin_forward(channel, view, *renderer);
        CHECK(!waiting && waiting.error() == render::material_issue::not_ready);
        CHECK(host.applied(channel) == point && first->objects().front().id == original);
        first.reset();
        auto latest = host.publish(channel);
        CHECK(latest && latest->applied() == point && latest->objects().size() == 1 &&
              latest->objects().front().id != original);
        CHECK(second->objects().front().id == original);
        sync(base->meshes, 2);
      }
      auto poses = base->meshes;
      sync(poses, 0);
      poses.front().world[3].x += 1.f;
      poses.push_back(poses.front());
      CHECK(!host.sync_meshes(channel, poses, resources) && host.applied(channel) == point);
      CHECK(!host.restore_meshes(channel, poses, resources) && host.applied(channel) == point);
      poses.pop_back();
      sync(poses, 1);
      sync(poses, 0);
      sync(base->meshes, 1);
      poses = base->meshes;
      ++poses.front().renderer.instance;
      sync(poses, 2);
      sync(poses, 0);
      auto invalid = poses;
      invalid.front().world[3].x = std::numeric_limits<float>::quiet_NaN();
      auto rejected = host.restore_meshes(channel, invalid, resources);
      CHECK(!rejected && rejected.error() == render::scene_issue::invalid_object);
      sync(poses, 0);
      auto stale = point;
      ++stale.sequence;
      auto restored = host.restore_meshes(channel, base->meshes, resources);
      CHECK(restored && *restored == 1);
      point = *host.applied(channel);
      CHECK(point.epoch > stale.epoch && !point.sequence);
      CHECK(!host.apply_meshes(channel, stale, base->meshes, {}, resources));
      sync(base->meshes, 0);
      auto empty = host.restore_meshes(channel, {}, resources);
      CHECK(empty && !*empty && host.applied(channel)->epoch > point.epoch);
      point = *host.applied(channel);
      sync(base->meshes, 1);
      auto wrong = view;
      wrong.camera.forward = {};
      CHECK(!host.begin_forward(channel, wrong, *renderer));
      auto initial = host.begin_forward(channel, view, *renderer);
      CHECK(initial && initial->size() == (loaded ? 1U : 0U));
      CHECK(!host.begin_forward(channel, view, *renderer));
      frame = 1;
    }
    if (frame == 11 && vertices) {
      if (!rejected_layout) {
        // 新材质需要 UV，旧网格只有位置与法线。发布失败须保留绿色绑定。
        auto previous = slot->current();
        auto changed = slot->refresh_surface(
            render_tasks(world), loaded->watch, library, draining,
            [&](const auto& binding) { return resources.accepts(shape_id, 0, binding); });
        if (!changed)
          return false;
        CHECK(!*changed && changed->error() == render::material_issue::incompatible);
        CHECK(previous && slot->current() == previous &&
              resources.accepts(shape_id, 0, previous->binding));
        CHECK(resources.remove(shape_id) && !resources.remove(shape_id));
        rejected_layout = true;
        loaded->watch.sync({});
      }
      auto uploaded_mesh = vertices->poll();
      if (!uploaded_mesh)
        return false;
      CHECK(*uploaded_mesh &&
            resources.install(shape_id, std::move(**uploaded_mesh), std::array{0.f}));
      vertices.reset();
      loaded->watch.request_mip(1);
    }
    if (frame == 11 && !stripe) {
      auto recovered = slot->refresh_surface(
          render_tasks(world), loaded->watch, library, draining,
          [&](const auto& binding) { return resources.accepts(shape_id, 0, binding); });
      if (!recovered)
        return false;
      CHECK(*recovered && slot->current());
      if (!coarse_bytes) {
        coarse_bytes = slot->current()->texture_bytes;
        CHECK(coarse_bytes > 0);
        loaded->watch.request_mip(0);
        return false;
      }
      CHECK(slot->current()->texture_bytes > coarse_bytes);
      resources.materials.insert_or_assign(surface_id, slot->current()->binding);
      sync_receiver(host, world);
      CHECK(host.begin_forward(channel, view, *renderer));
      // 独立的局部候选与共享绑定并存。
      stripe.emplace(host);
    }
    if (frame == 11 && !stripe->current()) {
      auto ready = stripe->refresh_surface(render_tasks(world), loaded->local, library, draining);
      if (!ready)
        return false;
      CHECK(*ready && stripe->current());
    }
    if (retired && retired->ready())
      retired.reset();
    if (frame == 13 &&
        (retired || std::ranges::any_of(draining, [](auto& task) { return !task.ready(); })))
      return false;
    if (stripe && stripe->pending()) {
      auto ready = stripe->poll();
      if (!ready)
        return false;
      CHECK(*ready && stripe->current());
      auto previous = stripe->current();
      CHECK(!stripe->update_surface(
          render_tasks(world), {0, UINT64_MAX, caors::unexpected{gneiss::asset::error::invalid}},
          library));
      CHECK(!stripe->pending() && stripe->current() == previous);
      bind_receiver(host, world, assets, previous->binding);
      CHECK(host.begin_forward(channel, view, *renderer));
    }
    auto install_caster = [&](render::joint_palette pose) {
      auto caster = read(world, observer, light, {&blocker, 1});
      CHECK(caster && skin.shape);
      auto& item = caster->meshes.front();
      if (skin.phase >= 2)
        item.world[3].y = -0.4f;
      service::mesh_resources table;
      CHECK(table.install(shape_id, *skin.shape, std::array{0.f}));
      table.materials.emplace(surface_id, *material);
      auto point = *host.applied(channel);
      ++point.sequence;
      if (pose.size()) {
        auto target = table.slot(point, item, 0);
        CHECK(target);
        table.deformed.emplace(
            blocker,
            service::mesh_resources::deformation{
                *target, pose, skin.phase == 1 && pose == skin.pose ? reference_radius : 6.f});
      }
      CHECK(host.apply_meshes(channel, point, caster->meshes, {}, table));
    };
    if (skin.pending) {
      if (!skin.ready(device))
        return false;
      install_caster(skin.pose);
      CHECK(host.begin_forward(channel, view, *renderer));
    }
    if (!graph) {
      auto next = host.take_forward(channel, view.id);
      if (!next)
        return false;
      CHECK(*next && host.take_forward(channel, view.id)->failed());
      if (frame == 1 || frame == 11) {
        auto outside = host.begin_pick(channel, view.id, {64, 32}, library);
        CHECK(!outside && outside.error() == render::pick_issue::invalid_parameter);
        auto hit = host.begin_pick(channel, view.id, {32, 32}, library);
        auto miss = host.begin_pick(channel, view.id,
                                    frame == 11 ? render::pick_point{23, 32} : render::pick_point{},
                                    library);
        CHECK(hit && miss);
        center.emplace(std::move(*hit));
        background.emplace(std::move(*miss));
      }
      if (frame == 4 && skin.pose.size()) {
        auto pick = host.begin_pick(channel, view.id, skin.point, library);
        CHECK(pick);
        skin.hit.emplace(std::move(*pick));
      }
      if (frame == 4 && !skin.phase) {
        auto old = host.begin_pick(channel, view.id, {14, 32}, library);
        CHECK(old);
        removed_pick.emplace(std::move(*old));
      }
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
      // 已经建好的图和拾取仍应使用旧姿态。
      if (frame == 4 && skin.pose.size())
        install_caster(skin.shifted);
      if (frame == 9) {
        // 旧图尚未提交。撤销驻留并更新场景，当前图仍须画出精细级。
        auto drop = host.stream_meshes(render_tasks(world), assets, resources, demands, {0, 0, 0});
        CHECK(drop.changed.size() == 1 && drop.changed.front() == shape_id && !drop.resident &&
              !drop.pending && !resources.evict(*detail));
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
      if (frame == 9) {
        auto usage = device.memory_usage();
        CHECK(usage && usage->resources.backing >= usage->resources.in_flight);
        std::printf("last draw resources=%llu staging=%llu\n",
                    static_cast<unsigned long long>(usage->resources.in_flight),
                    static_cast<unsigned long long>(usage->staging.in_flight));
      }
      download = std::move(result->download);
    }
    auto result = download->status();
    if (!result)
      return false;
    CHECK(*result);
    if (frame == 9) {
      auto usage = device.memory_usage();
      CHECK(usage);
      if (usage->resources.in_flight || usage->staging.in_flight)
        return false;
      std::puts("SHADER_OK=draw-retired");
    }
    // 故意跨帧轮询。相机或光照更新不改变已发出请求的像素映射。
    if ((frame == 2 || frame == 11) && center) {
      auto picked = host.take_pick(*center);
      if (!picked)
        return false;
      CHECK(*picked && **picked && (***picked).entity == receiver);
      auto stamp = ecs.version<gneiss::mesh_renderer>(receiver);
      if (!stamp)
        stamp = ecs.version<gneiss::mesh_renderer_description>(receiver);
      CHECK(stamp && stamp->instance == (***picked).instance);
      CHECK(host.take_pick(*center)->error() == render::pick_issue::consumed);
      center.reset();
    }
    if ((frame == 2 || frame == 11) && background) {
      auto missed = host.take_pick(*background);
      if (!missed)
        return false;
      CHECK(*missed && !**missed);
      background.reset();
    }
    if (frame == 4 && removed_pick) {
      if (!reinstalled) {
        // 同一实体仍在，组件重装后像素也不变。旧回读必须按代理身份作废。
        auto before = read(world, observer, light, {&blocker, 1});
        CHECK(before && ecs.remove<gneiss::mesh_renderer_description>(blocker));
        CHECK(ecs.install(blocker, before->meshes.front().resources));
        auto after = read(world, observer, light, {&blocker, 1});
        CHECK(after &&
              after->meshes.front().renderer.instance != before->meshes.front().renderer.instance);
        auto point = *host.applied(channel);
        ++point.sequence;
        CHECK(host.apply_meshes(channel, point, after->meshes, {}, resources));
        reinstalled = true;
      }
      auto gone = host.take_pick(*removed_pick);
      if (!gone)
        return false;
      CHECK(!*gone && gone->error() == render::pick_issue::stale_object);
      removed_pick.reset();
      std::puts("SHADER_OK=pick");
    }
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
      auto point = *host.applied(channel);
      ++point.sequence;
      auto gap = point;
      ++gap.sequence;
      CHECK(!host.apply_meshes(channel, gap, caster->meshes, {}, resources));
      CHECK(host.apply_meshes(channel, point, caster->meshes, {}, resources));
    } else if (frame == 4) {
      if (!skin.phase)
        shadowed = pixel(32, 0);
      if (skin.hit) {
        auto picked = host.take_pick(*skin.hit);
        if (!picked)
          return false;
        CHECK(*picked && **picked && (***picked).entity == blocker);
        skin.hit.reset();
      }
      if (skin.compare(bytes)) {
        ++skin.phase;
        download.reset();
        graph.reset();
        skin.begin(host, device, triangle);
        return false;
      }
      auto snapshot = read(world, observer, light, {&blocker, 1});
      CHECK(snapshot && ecs.destroy(blocker));
      CHECK(!read(world, observer, light, {&blocker, 1}) &&
            snapshot->meshes.front().world[3].z == 0.55f);
      auto point = *host.applied(channel);
      ++point.sequence;
      CHECK(!host.apply_meshes(channel, point, snapshot->meshes, {&blocker, 1}, resources));
      auto remaining = read(world, observer, light, {&receiver, 1});
      CHECK(remaining);
      auto delta = host.sync_meshes(channel, remaining->meshes, resources);
      CHECK(delta && *delta == 1 && host.applied(channel) == point);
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
      if (!publish(device, world))
        return false;
      resources.materials.insert_or_assign(surface_id, *material);
      auto base = read(world, observer, light, {&receiver, 1});
      auto point = *host.applied(channel);
      ++point.sequence;
      CHECK(base && !host.apply_meshes(channel, point, {}, {&blocker, 1}, resources));
      auto delta = host.sync_meshes(channel, base->meshes, resources);
      CHECK(delta && *delta == 1 && host.applied(channel) == point);
    } else if (frame == 6 && loaded) {
      CHECK(pixel(32, 1) > pixel(32, 0) + 30 && pixel(16, 0) == pixel(16, 1));
      if (!replacement) {
        auto task =
            world.spawn(assets.load_async(detail->version.reference(), detail->version.profile()));
        CHECK(task);
        replacement.emplace(std::move(*task));
      }
      if (!replacement->ready()) {
        return false;
      }
      if (!uploaded) {
        auto blocked = host.stream_meshes(render_tasks(world), assets, resources, demands,
                                          {0, 1, 1, 0, fine_bytes - 1});
        CHECK(!blocked.uploads && !blocked.upload_bytes && blocked.pending == 1);
      }
      auto progress = host.stream_meshes(render_tasks(world), assets, resources, demands,
                                         {0, 1, 1, 0, fine_bytes, fine_bytes});
      uploaded += progress.upload_bytes;
      CHECK(uploaded <= fine_bytes);
      CHECK(!progress.failed && !progress.reads && progress.uploads <= 1);
      if (progress.pending) {
        CHECK(progress.changed.empty() && progress.pending == 1);
        return false;
      }
      CHECK(progress.resident == 1 && progress.changed.size() == 1 &&
            progress.changed.front() == shape_id);
      CHECK(uploaded == fine_bytes && progress.resident_bytes == fine_bytes);
      auto current = std::move(*replacement).get();
      CHECK(current && current->revision() > detail->version.revision());
      service::mesh_level newer{*current, detail->index};
      CHECK(!resources.evict(newer));
      auto stale =
          host.stream_meshes(render_tasks(world), assets, resources, {&newer, 1}, {1, 1, 1});
      CHECK(!stale.reads && !stale.pending && stale.changed.empty() && stale.resident == 1);
      replacement.reset();
      sync_receiver(host, world);
    } else if (frame == 7 || frame == 8) {
      // 正交投影下只改变观察距离。中间级缺失时必须回退到粗级。
      if (frame == 7) {
        CHECK(pixel(16, 1) > pixel(16, 0) + 30);
      } else {
        CHECK(pixel(16, 0) == pixel(16, 1) && pixel(32, 1) > pixel(32, 0) + 30);
        // 中间级进入设备请求阶段后再切回近景，下一轮须撤销交付。
        auto upload =
            host.stream_meshes(render_tasks(world), assets, resources, demands, {0, 1, 1});
        CHECK(!upload.failed && upload.pending == 1 && upload.changed.empty());
        if (!upload.uploads) {
          return false;
        }
        auto paused =
            host.stream_meshes(render_tasks(world), assets, resources, demands, {0, 0, 1});
        CHECK(!paused.uploads && paused.pending == 1 && paused.changed.empty());
      }
      caors::transform pose;
      pose.translation.z = frame == 7 ? 3.f : 2.f;
      CHECK(ecs.replace(*ecs.version<caors::transform>(observer), pose));
    } else if (frame == 9) {
      CHECK(pixel(16, 1) > pixel(16, 0) + 30);
    } else {
      if (frame == 11) {
        CHECK(pixel(32, 2) > pixel(32, 0) + 30 && pixel(32, 2) > pixel(32, 1) + 30);
        CHECK(pixel(23, 0) == pixel(0, 0) && pixel(23, 1) == pixel(0, 1) &&
              pixel(23, 2) == pixel(0, 2));
        std::puts("SHADER_OK=pick-mask");
        std::puts("SHADER_OK=forward-uv1");
        edit_receiver(host, world, assets);
        graph.reset();
        download.reset();
        ++frame;
        return false;
      } else if (frame == 12) {
        // 同一网格与材质，中心对象变红，右侧仍是共享的蓝色。
        CHECK(pixel(32, 0) > pixel(32, 2) + 30 && pixel(52, 2) > pixel(52, 0) + 30);
        loaded->watch.sync({});
        auto before = slot->current();
        CHECK(before &&
              !slot->refresh_surface(render_tasks(world), loaded->watch, library, draining));
        CHECK(slot->pending());
        auto handle = assets.acquire(gneiss::asset::ref<gneiss::material>{surface_id});
        CHECK(handle);
        gneiss::rendering::material_watch reading{assets, std::move(*handle), "surface"};
        auto waiting = reading.poll(render_tasks(world));
        CHECK(waiting && !*waiting && reading.refreshing());
        CHECK(assets.remove(surface_id));
        auto stopped = reading.poll(render_tasks(world));
        CHECK(!stopped && stopped.error() == gneiss::asset::error::removed &&
              !reading.refreshing());
        auto removed = slot->refresh_surface(render_tasks(world), loaded->watch, library, draining);
        CHECK(removed && !*removed && !slot->pending() && slot->current() == before);
        sync_receiver(host, world);
        graph.reset();
        download.reset();
        ++frame;
        CHECK(host.begin_forward(channel, view, *renderer));
        return false;
      } else if (frame == 13) {
        CHECK(pixel(32, 2) > pixel(32, 0) + 30 && pixel(52, 2) > pixel(52, 0) + 30);
        auto removed = loaded->local.poll(render_tasks(world));
        CHECK(!removed && removed.error() == gneiss::asset::error::removed);
        draining.clear();
        std::puts("SHADER_OK=forward-reload");
        std::puts("SHADER_OK=forward-slot");
      } else {
        CHECK(pixel(32, 1) > pixel(32, 0) + 30);
      }
      if (loaded && frame == 10) {
        CHECK(frame == 10 && pixel(16, 0) == pixel(16, 1));
        // 同时恢复两级，每轮最多发起一次读取和推进一次上传。
        const std::array both{*detail, service::mesh_level{detail->version, 1}};
        auto restore = host.stream_meshes(render_tasks(world), assets, resources, both, {1, 1, 2});
        CHECK(!restore.failed && restore.reads <= 1 && restore.uploads <= 1 &&
              restore.changed.size() <= 1);
        if (restore.resident != 2) {
          CHECK(restore.pending);
          return false;
        }
        CHECK(restore.resident_bytes == fine_bytes + fine_bytes / 2);
        auto touch = host.stream_meshes(render_tasks(world), assets, resources, {&both.back(), 1},
                                        {0, 0, 2});
        CHECK(touch.resident == 2 && touch.changed.empty());
        auto trim = host.stream_meshes(render_tasks(world), assets, resources, {},
                                       {0, 0, 2, 0, 0, fine_bytes / 2});
        CHECK(trim.resident == 1 && trim.resident_bytes == fine_bytes / 2 &&
              trim.changed.size() == 1 && trim.changed.front() == shape_id &&
              !resources.evict(both.front()) && resources.evict(both.back()));

        detail.reset();
        std::puts("SHADER_OK=forward-lod");
        std::puts("SHADER_OK=forward-package");
        // 中心仅在 UV1 加 0.25 偏移后命中蓝色，左侧三角形内的像素落在透明孔洞。
        CHECK(assets.install_package(loaded->mapped));
        service::flat_mesh mapped{{}, 1.1f, {}, 10};
        for (std::size_t i = 0; i < std::size(triangle); i += 6) {
          auto vertex = std::span{triangle}.subspan(i, 6);
          mapped.vertices.insert(mapped.vertices.end(), vertex.begin(), vertex.end());
          mapped.vertices.insert(mapped.vertices.end(),
                                 {0.125f, 0.5f, 0.375f + 0.625f * vertex[0], 0.5f});
        }
        vertices.emplace(host.upload(std::move(mapped)));
        graph.reset();
        download.reset();
        ++frame;
        return false;
      }
      // 即使同一视图编号恢复原尺寸，旧请求也不能跨过目标代次。
      auto resized = host.begin_pick(channel, view.id, {32, 32}, library);
      auto alternate = view;
      alternate.extent.width = 80;
      CHECK(resized && host.begin_forward(channel, alternate, *renderer));
      auto stale_size = host.take_pick(*resized);
      CHECK(stale_size && !*stale_size && stale_size->error() == render::pick_issue::stale_object);
      CHECK(host.take_pick(*resized)->error() == render::pick_issue::consumed);
      CHECK(host.release_view(channel, view.id) && !host.release_view(channel, view.id));
      CHECK(host.begin_forward(channel, view, *renderer));
      auto in_flight = host.begin_pick(channel, view.id, {32, 32}, library);
      CHECK(in_flight);
      // 替换候选失败时继续使用原场景。新 World 独立提交相机、灯光和网格后才解绑旧场景。
      auto* replacement = project.create_world();
      CHECK(replacement);
      auto other = bindings.attach(*replacement);
      auto& data = replacement->entities();
      auto eye = data.create(), lamp = data.create(), model = data.create();
      auto original = host.applied(channel);
      auto mesh = read(world, observer, light, {&receiver, 1});
      caors::transform eye_pose;
      eye_pose.translation.z = 2.f;
      CHECK(other && mesh && data.install(eye, camera{}) && data.install(eye, eye_pose) &&
            data.install(model, mesh->meshes.front().resources) && data.propagate());
      gneiss::extract::mesh_queue incoming(*replacement, other, *host.applied(other), {&model, 1});
      CHECK(!incoming.capture(*replacement, eye, lamp) && host.applied(channel) == original &&
            host.publish(channel) && host.applied(other)->sequence == 0);
      CHECK(data.install(lamp, sun{}) && incoming.capture(*replacement, eye, lamp));
      auto next_view = view;
      const auto& values = incoming.front()->values;
      const auto& lens = values.projection;
      next_view.camera = {values.eye,
                          values.forward,
                          values.up,
                          lens.near_distance,
                          lens.far_distance,
                          lens.vertical_fov,
                          lens.orthographic_height};
      next_view.sun = {values.direction, values.light.lux, values.light.color};
      CHECK(incoming.apply(host, resources) && host.begin_forward(other, next_view, *renderer));
      CHECK(bindings.detach(world));
      auto stale_world = host.take_pick(*in_flight);
      CHECK(stale_world && !*stale_world &&
            stale_world->error() == render::pick_issue::stale_object);
      CHECK(host.take_pick(*in_flight)->error() == render::pick_issue::consumed);
      CHECK(host.take_forward(channel, view.id)->failed() &&
            host.publish(other)->objects().size() == 1);
      incoming.close();
      CHECK(bindings.detach(*replacement));
      replacement->request_stop();
      std::puts("SHADER_OK=pick-switch");
      std::puts("SHADER_OK=forward");
      return true;
    }
    download.reset();
    graph.reset();
    ++frame;
    CHECK(ecs.propagate());
    sample(world);
    auto feedback = host.begin_forward(channel, view, *renderer);
    CHECK(feedback);
    if (loaded) {
      CHECK(feedback->size() == 1 && feedback->front().index == (frame == 8 ? 1U : 0U));
      if (frame == 6) {
        detail.emplace(feedback->front());
        auto second = view;
        second.id = 2;
        second.importance = 2;
        auto other = host.begin_forward(channel, second, *renderer);
        CHECK(other && other->size() == 1 && other->front().importance == 2);
        auto abandoned = host.begin_pick(channel, second.id, {32, 32}, library);
        CHECK(abandoned && host.release_view(channel, second.id));
        auto gone = host.take_pick(*abandoned);
        CHECK(gone && !*gone && gone->error() == render::pick_issue::stale_object);
        demands = *feedback;
        demands.push_back(other->front());
        check_admission(host, world, assets);
      } else if (frame == 8) {
        demands = *feedback;
        auto middle =
            host.stream_meshes(render_tasks(world), assets, resources, demands, {1, 0, 1});
        CHECK(middle.reads == 1 && middle.pending == 1 && middle.resident == 1 &&
              middle.changed.empty());
      } else if (frame == 9) {
        demands = *feedback;
        auto back = host.stream_meshes(render_tasks(world), assets, resources, demands, {1, 1, 1});
        CHECK(back.cancelled == 1 && !back.pending && !back.reads && !back.uploads &&
              back.resident == 1 && back.changed.empty());
      }
    } else {
      CHECK(feedback->empty());
    }
    return false;
  }
};
}
