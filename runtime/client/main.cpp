// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#define SDL_MAIN_HANDLED
#include "render_extract.h"
#include "service.h"
#include "standard.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <gneiss/application/application.h>
#include <gneiss/function/ecs/entity_store.h>
#include <granit/gpu/shader_library.h>
#include <granit/integrations/sdl3/gpu_surface.h>
#include <granit/standard/material/surface.h>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace gneiss;
namespace gpu = granit::gpu;
namespace rd = granit::rendering;
namespace sdl = granit::integration::sdl3;
namespace fs = std::filesystem;
using rendering::service;
using clock_type = std::chrono::steady_clock;
constexpr auto sample_id = caors::guid::literal("6a45e7c2-648e-45a2-aef7-d3e22a3b84d9");
constexpr auto surface_id = caors::guid::literal("ed0842db-c5ac-42c0-99ba-1a9a2264f66f");

void require(bool valid, const char* message) {
  if (!valid) {
    throw std::runtime_error(message);
  }
}

template <class T> auto take(T result, const char* message) {
  require(bool(result), message);
  return std::move(result).value();
}

struct quit {};
// 主线程独占。等待设备和资产任务时仍处理窗口事件，不递归推进模拟帧。
struct host {
  application& app;
  gpu::instance& root;
  SDL_Window* window;
  const char* capture{};
  std::optional<rd::post_filter> preview;

  void pump() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_QUIT ||
          (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
           event.window.windowID == SDL_GetWindowID(window)) ||
          (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)) {
        throw quit{};
      }
    }
    root.poll();
    app.poll();
  }

  template <class F> auto wait(F next, const char* message) {
    for (;;) {
      pump();
      auto result = next();
      if (result) {
        return take(std::move(*result), message);
      }
      SDL_Delay(1);
    }
  }

  gpu::pixel_extent pixels() const {
    int width{}, height{};
    if (!SDL_GetWindowSizeInPixels(window, &width, &height)) {
      throw std::runtime_error(SDL_GetError());
    }
    if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) || width <= 0 || height <= 0) {
      return {};
    }
    return {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
  }
};

io::bytes read_file(const fs::path& path, std::size_t limit) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  const auto size = file.tellg();
  require(size > 0 && static_cast<std::uint64_t>(size) <= limit, "场景文件缺失、为空或超过限制");
  std::vector<std::byte> data(static_cast<std::size_t>(size));
  file.seekg(0);
  require(bool(file.read(reinterpret_cast<char*>(data.data()), size)), "场景文件读取失败");
  return io::bytes::copy(data);
}

// 只接受 assetc 生成的单分包目录。清单与包放在一起，只用于一致性检查。
caors::sha256_digest manifest_digest(const fs::path& folder) {
  const auto bytes = read_file(folder / "manifest.txt", 4096);
  const auto data = bytes.view();
  std::string_view text{reinterpret_cast<const char*>(data.data()), data.size()};
  constexpr std::string_view marker = "\nGNMS1 1 ";
  auto pos = text.find(marker);
  require(pos != text.npos, "需要单分包 GNMS1 构建清单");
  text.remove_prefix(pos + marker.size());
  caors::sha256_digest digest{};
  require(text.size() >= 64 && text.find_first_not_of("\r\n", 64) == text.npos, "清单摘要长度错误");
  for (auto& byte : digest) {
    unsigned value{};
    auto end = text.data() + 2;
    auto decoded = std::from_chars(text.data(), end, value, 16);
    require(decoded.ec == std::errc{} && decoded.ptr == end, "清单摘要格式错误");
    byte = static_cast<std::byte>(value);
    text.remove_prefix(2);
  }
  return digest;
}

service::flat_mesh load_scene(host& h, world& owner, const fs::path& folder, caors::guid entry) {
  auto& manager = h.app.project()->assets();
  auto load = [&](auto task, const char* message) {
    auto handle = take(owner.spawn(std::move(task)), "World 未接纳加载任务");
    while (!handle.ready()) {
      h.pump();
      SDL_Delay(1);
    }
    return take(std::move(handle).get(), message);
  };
  auto digest = manifest_digest(folder);
  auto manifest = read_file(folder / "assets.gnms", 1u << 20);
  std::vector<io::file_handle> files;
  files.push_back(io::file_handle::memory(h.app.storage().state(),
                                          read_file(folder / "part-0.gnpk", 64u << 20)));
  auto package = load(asset::package::open_set_async(std::move(manifest), digest, std::move(files)),
                      "场景分包校验失败");
  require(bool(manager.install_package(package)), "安装场景包失败");
  auto scene =
      load(manager.load_async(asset::ref<scene_record>{entry}, 1), "找不到目标 1 的入口场景");
  require(!scene->geometry.empty(), "入口场景缺少网格引用");
  auto geometry = load(manager.load_async(scene->geometry, 1), "场景网格加载失败");
  auto levels = load(asset::load_lods(manager, geometry, {}), "网格基础级读取失败");
  return take(service::prepare_flat_mesh(levels, geometry.chunk_count() - 2), "网格基础级无效");
}

rd::post_filter filter(host& h, gpu::device& d, const gpu::shader_library& library,
                       rd::post_effect effect, gpu::texture_format format) {
  auto pending = take(rd::post_request::begin(d, library, effect, format), "创建后处理请求失败");
  return h.wait([&] { return pending.try_take(d); }, "后处理管线准备失败");
}

rd::forward_renderer renderer(host& h, gpu::device& d, const gpu::shader_library& library) {
  std::array<caors::vec3, 24> faces;
  faces.fill({0.03f, 0.055f, 0.105f});
  auto baked = take(rd::environment_asset::bake(2, faces, 16), "环境光生成失败");
  rd::environment_request request(d, baked);
  auto map = h.wait([&] { return request.try_take(d); }, "环境光上传失败");
  auto tone = filter(h, d, library, rd::post_effect::tone_map, gpu::texture_format::rgba8_unorm);
  return take(rd::forward_renderer::create(d, library, tone, {map, 0.45f}),
              "创建 Forward 管线失败");
}

rd::material material_for(host& h, gpu::device& d, const gpu::shader_library& library) {
  auto definition =
      take(rd::standard_surface::create(library.find_program("standard", "mesh_unlit")),
           "标准材质程序缺失");
  rd::material_instance item(definition);
  require(rd::standard_surface::apply(
              item, {.base_color = {0.08f, 0.65f, 0.82f, 1}, .metallic = 0.18f, .roughness = 0.32f})
              .ok(),
          "标准材质布局不兼容");
  auto prepared = take(item.prepare(d), "材质准备失败");
  return h.wait([&] { return item.try_publish(d, prepared); }, "材质发布失败");
}

// 仅窗口验收启用。读回与呈现取自同一帧的色调映射输出。
void verify_frame(host& h, gpu::readback_data image) {
  const auto bytes = image.bytes.view();
  require(image.width && image.height && bytes.size() == 4ull * image.width * image.height,
          "读回尺寸无效");
  auto center = (std::size_t{image.height / 2} * image.width + image.width / 2) * 4;
  int difference = 0;
  for (std::size_t i = 0; i < 3; ++i) {
    difference +=
        std::abs(std::to_integer<int>(bytes[center + i]) - std::to_integer<int>(bytes[i]));
  }
  std::printf("frame %ux%u contrast=%d\n", image.width, image.height, difference);
  require(difference > 20, "窗口帧中心与背景无明显差异");
  if (h.capture) {
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> pixels{
        SDL_CreateSurface(static_cast<int>(image.width), static_cast<int>(image.height),
                          SDL_PIXELFORMAT_RGBA32),
        SDL_DestroySurface};
    require(pixels &&
                SDL_ConvertPixels(pixels->w, pixels->h, SDL_PIXELFORMAT_RGBA32, bytes.data(),
                                  pixels->w * 4, pixels->format, pixels->pixels, pixels->pitch) &&
                SDL_SavePNG(pixels.get(), h.capture),
            "写入预览图失败");
    h.capture = nullptr;
  }
}

// 一旦提交已接纳，只能重试呈现，不能再次提交同一组命令。
bool present(host& h, gpu::device& d, gpu::swapchain& chain,
             granit::render_graph::execution& graph) {
  take(graph.begin(d), "开始录制失败");
  while (!take(graph.poll(d), "录制失败")) {
    h.pump();
    SDL_Delay(1);
  }
  auto acquired = chain.try_acquire();
  while (!acquired && acquired.error().issue == gpu::acquire_issue::not_ready) {
    h.pump();
    if (!h.pixels().width) {
      return false;
    }
    SDL_Delay(1);
    acquired = chain.try_acquire();
  }
  if (!acquired && (acquired.error().issue == gpu::acquire_issue::outdated ||
                    acquired.error().issue == gpu::acquire_issue::paused)) {
    return false;
  }
  auto image = take(std::move(acquired), "交换链图像获取失败");
  auto sent = take(graph.submit(d, image), "图形提交失败");
  while (sent.retry_after_poll()) {
    h.pump();
    SDL_Delay(1);
    sent = take(graph.submit(d, image), "图形重试失败");
  }
  require(sent.accepted() && sent.observer.has_value(), "设备未接纳图形提交");
  for (;;) {
    auto shown = chain.present(image, sent.observer->point());
    if (shown.disposition == gpu::present_disposition::retained &&
        shown.error == caors::errc::pending) {
      h.pump();
      SDL_Delay(1);
      continue;
    }
    if (shown.state == gpu::target_state::outdated) {
      return false;
    }
    require(shown.error.ok() && image.empty(), "呈现失败");
    break;
  }
  h.wait([&] { return sent.observer->status(); }, "绘制未正常完成");
  if (h.preview) {
    require(sent.download.has_value(), "缺少窗口验收读回");
    verify_frame(h, h.wait([&] { return sent.download->status(); }, "窗口帧读回失败"));
  }
  return true;
}

struct stage {
  world& owner;
  service& graphics;
  service::mesh_resources resources;
  ecs::entity_id observer, light, model;

  stage(host& h, world& w, service& api, service::flat_mesh data, rd::material material)
      : owner(w), graphics(api) {
    require(graphics.attach(owner), "无法绑定渲染世界");
    require(bool(data.source), "缺少网格来源");
    const auto shape = data.source->version.reference();
    auto upload = graphics.upload(std::move(data));
    auto mesh = h.wait([&] { return upload.poll(); }, "上传几何失败");
    // 本宿主仅展示基础网格，不为资产推测距离阈值。
    require(resources.install(shape.id(), std::move(mesh), std::array{0.f}),
            "窗口样例需要单级网格");
    resources.materials.emplace(surface_id, std::move(material));
    auto& entities = owner.entities();
    observer = entities.create();
    light = entities.create();
    model = entities.create();
    caors::transform eye, lamp;
    eye.translation.z = 3.6f;
    lamp.rotation = glm::angleAxis(-0.65f, caors::vec3{1, 0, 0});
    extract::mesh_renderer refs{shape, asset::ref<gneiss::material>{surface_id}};
    require(entities.install(observer, eye) && entities.install(observer, extract::camera{}) &&
                entities.install(light, lamp) && entities.install(light, extract::sun{5}) &&
                entities.install(model, caors::transform{}) && entities.install(model, refs),
            "无法创建相机、光源或网格实体");
  }

  service::observation update(gpu::pixel_extent extent, float angle) {
    auto& entities = owner.entities();
    caors::transform pose;
    pose.rotation =
        glm::angleAxis(0.24f, caors::vec3{1, 0, 0}) * glm::angleAxis(angle, caors::vec3{0, 1, 0});
    auto version = entities.version<caors::transform>(model);
    require(version && entities.replace(*version, pose) && entities.propagate(),
            "更新场景姿态失败");
    auto scene = extract::read(owner, observer, light, {&model, 1});
    auto point = graphics.applied(owner);
    require(scene && point, "提取场景失败");
    ++point->sequence;
    take(graphics.apply_meshes(owner, *point, scene->meshes, {}, resources), "应用网格变更失败");
    const auto& projection = scene->projection;
    return {1,
            extent,
            {scene->eye, scene->forward, scene->up, projection.near_distance,
             projection.far_distance, projection.vertical_fov, projection.orthographic_height},
            {scene->direction, scene->light.lux, scene->light.color},
            {.resolution = 1024, .cascade_count = 1, .distance = 6, .depth_bias = 0.004f},
            {}};
  }
};

bool draw(host& h, gpu::device& device, gpu::swapchain& chain, stage& scene,
          const rd::forward_renderer& forward, const rd::post_filter& encode,
          const service::observation& view, std::uint64_t frame) {
  take(scene.graphics.begin_forward(scene.owner, view, forward), "准备 Forward 视图失败");
  auto recipe = h.wait([&] { return scene.graphics.take_forward(scene.owner, view.id); },
                       "生成 Forward 绘制失败");
  if (h.preview) {
    auto copy = take(h.preview->apply(recipe.color), "创建验收颜色转换失败");
    recipe.definition.add(rd::requirement::required, [copy](const auto&) { return copy; });
    recipe.definition.add_texture_readback("Gneiss.Client", copy.color());
  }
  auto output = take(encode.to_surface(recipe.color), "交换链颜色编码失败");
  recipe.definition.add(rd::requirement::required, [output](const auto&) { return output; });
  auto pipeline = take(recipe.definition.instantiate(device), "实例化渲染管线失败");
  auto built = take(pipeline.build(device, {frame, 1, 1, view.extent.width, view.extent.height,
                                            gpu::texture_format::rgba16_float}),
                    "渲染图构建失败");
  granit::render_graph::execution graph(std::move(built.plan));
  return present(h, device, chain, graph);
}

void run(host& h, const fs::path& folder, caors::guid entry, bool smoke) {
  auto* owner = h.app.project()->create_world();
  require(owner != nullptr, "创建 World 失败");
  auto data = load_scene(h, *owner, folder, entry);
  auto surface = take(sdl::create_surface(h.root, h.window), "SDL 窗口不支持 Vulkan Surface");
  const std::array targets{surface.ref()};
  auto opening = h.root.request_device({.required_surfaces = targets});
  auto device = h.wait([&] { return opening.try_take(); }, "未找到支持当前窗口的 Vulkan 设备");
  service graphics(device);
  auto library =
      take(gpu::shader_library::load_archive(gneiss_standard::archive()), "标准 Shader 归档无效");
  if (smoke) {
    h.preview =
        filter(h, device, library, rd::post_effect::encode_srgb, gpu::texture_format::rgba8_unorm);
  }
  stage scene(h, *owner, graphics, std::move(data), material_for(h, device, library));
  auto forward = renderer(h, device, library);
  auto config = [&](gpu::pixel_extent extent) {
    auto caps = take(device.query_surface(surface.ref()), "查询 Surface 失败");
    return take(caps.recommend(extent), "无法为窗口选择交换链");
  };
  auto requested = h.pixels();
  while (!requested.width) {
    h.pump();
    SDL_Delay(16);
    requested = h.pixels();
  }
  auto pending = device.request_swapchain(surface.ref(), config(requested));
  auto chain = h.wait([&] { return pending.try_take(); }, "创建交换链失败");
  auto actual = take(chain.configuration(), "交换链配置不可用");
  auto encode = filter(h, device, library, rd::post_effect::encode_srgb, actual.color.format);
  std::uint64_t frame = 0;
  unsigned shown = 0;
  bool resized = false, outdated = false;
  auto last = clock_type::now();
  float angle = 0.45f;
  for (;;) {
    h.pump();
    auto pixels = h.pixels();
    if (!pixels.width) {
      SDL_Delay(16);
      last = clock_type::now();
      continue;
    }
    if (outdated || pixels.width != requested.width || pixels.height != requested.height ||
        chain.state() == gpu::target_state::outdated) {
      take(chain.request_reconfigure(config(pixels)), "交换链重配失败");
      while (chain.state() == gpu::target_state::reconfiguring) {
        h.pump();
        SDL_Delay(1);
      }
      auto next = take(chain.configuration(), "新交换链配置不可用");
      if (next.color.format != actual.color.format) {
        encode = filter(h, device, library, rd::post_effect::encode_srgb, next.color.format);
      }
      resized |=
          next.pixels.width != actual.pixels.width || next.pixels.height != actual.pixels.height;
      requested = pixels;
      actual = next;
      outdated = false;
      continue;
    }
    const auto now = clock_type::now();
    auto delta = std::min(0.1, std::chrono::duration<double>(now - last).count());
    last = now;
    require(h.app.tick(simulation_clock::seconds{delta}), "模拟帧失败");
    angle += static_cast<float>(delta) * 0.6f;
    auto view = scene.update(actual.pixels, angle);
    if (!draw(h, device, chain, scene, forward, encode, view, ++frame)) {
      outdated = true;
      continue;
    }
    if (smoke) {
      ++shown;
      if (shown == 1) {
        require(SDL_SetWindowSize(h.window, 720, 480), "请求窗口缩放失败");
      } else if (resized && shown >= 3) {
        break;
      }
    }
  }
  require(graphics.detach(*owner), "解绑 World 失败");
}

int client(const fs::path& folder, caors::guid entry, bool smoke, const char* capture) {
  using window_ptr = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
  window_ptr window(
      SDL_CreateWindow("Gneiss", 960, 600, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY),
      SDL_DestroyWindow);
  require(window != nullptr, SDL_GetError());
  auto kind = take(sdl::presentation_source(), "当前 SDL 驱动不支持呈现");
  gpu::instance_desc desc;
  desc.presentation_sources = {&kind, 1};
  auto root = take(gpu::create_instance(desc), "Vulkan 实例创建失败");
  application app;
  int status = 0;
  try {
    require(app.start() == start_result::ready, "应用启动失败");
    host h{app, root, window.get(), capture, {}};
    run(h, folder, entry, smoke);
  } catch (const quit&) {
    if (smoke) {
      status = 1;
    }
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    status = 1;
  }
  // 所有绘制、交换链和 Surface 的持有者已经退出，窗口仍保持有效。
  app.request_stop();
  root.request_close();
  while (app.phase() != application_phase::stopped || !root.close_status().drained()) {
    app.poll();
    root.poll();
    SDL_Delay(1);
  }
  require(root.close_status().error().ok(), "设备排空时发生故障");
  if (smoke && status == 0) {
    std::puts("CLIENT_OK");
  }
  return status;
}
}

int main(int argc, char** argv) {
  SDL_SetMainReady();
  bool smoke = (argc == 2 || argc == 3) && std::string_view{argv[1]} == "--smoke";
  auto entry = sample_id;
  if (argc == 3 && !smoke) {
    auto parsed = caors::guid::parse(argv[2]);
    if (!parsed || parsed->is_nil()) {
      return 2;
    }
    entry = *parsed;
  } else if (argc != 1 && !smoke) {
    std::fputs("用法 gneiss_client [--smoke [预览.png] | 分包目录 场景GUID]\n", stderr);
    return 2;
  }
  int status = 1;
  try {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      throw std::runtime_error(SDL_GetError());
    }
    const auto* base = SDL_GetBasePath();
    require(base != nullptr, "无法定位程序目录");
    std::string_view utf8{argc == 3 && !smoke ? argv[1] : base};
    fs::path path{std::u8string(utf8.begin(), utf8.end())};
    if (argc != 3 || smoke) {
      path /= "scene";
    }
    status = client(path, entry, smoke, smoke && argc == 3 ? argv[2] : nullptr);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
  }
  SDL_Quit();
  return status;
}
