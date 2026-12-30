// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#define SDL_MAIN_HANDLED
#include "compatibility.h"
#include "components.h"
#include "render_queue.h"
#include "standard.h"
#ifdef GNEISS_KNIGHT
#include "player.h"
#endif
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
#include <gneiss/function/scene/mesh_renderer.h>
#include <gneiss/function/scene/scene_instance.h>
#include <granit/gpu/shader_library.h>
#include <granit/integrations/sdl3/gpu_surface.h>
#include <granit/standard/material/surface.h>
#include <memory>
#include <optional>
#include <set>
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
  bool prefab{};
#ifdef GNEISS_KNIGHT
  bool check_knights{};
  bool skinned{};
  std::array<std::uint64_t, 2> last_pixels{};
  unsigned checked_frames{};
#endif
  std::optional<rd::pick_point> click{};
  bool mapping_changed{};

  void pump() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      if (event.type == SDL_EVENT_WINDOW_RESIZED ||
          event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
          event.type == SDL_EVENT_WINDOW_MINIMIZED) {
        mapping_changed = true;
        click.reset();
      }
      if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
          event.button.windowID == SDL_GetWindowID(window) &&
          event.button.button == SDL_BUTTON_LEFT) {
        int w{}, h{};
        auto size = pixels();
        double x = event.button.x, y = event.button.y;
        if (size.width && SDL_GetWindowSize(window, &w, &h) && x >= 0 && y >= 0 && x < w && y < h)
          click = rd::pick_point{static_cast<std::uint32_t>(x * size.width / w),
                                 static_cast<std::uint32_t>(y * size.height / h)};
      }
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

  template <class T> auto await_result(T handle) {
    while (!handle.ready()) {
      pump();
      SDL_Delay(1);
    }
    return std::move(handle).get();
  }
  template <class T> auto await_asset(world& owner, T task) {
    return await_result(take(owner.spawn(std::move(task)), "World 未接纳加载任务"));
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

// 分包顺序由 GNMS 决定。随包清单仅用于一致性检查。
struct package_set {
  unsigned count{};
  caors::sha256_digest digest{};
};
package_set read_manifest(const fs::path& folder) {
  const auto bytes = read_file(folder / "manifest.txt", 4096);
  const auto data = bytes.view();
  std::string_view text{reinterpret_cast<const char*>(data.data()), data.size()};
  constexpr std::string_view marker = "\nGNMS1 ";
  auto pos = text.find(marker);
  require(pos != text.npos, "需要 GNMS1 构建清单");
  text.remove_prefix(pos + marker.size());
  package_set info;
  auto count = std::from_chars(text.data(), text.data() + text.size(), info.count);
  require(count.ec == std::errc{} && count.ptr != text.data() + text.size() && *count.ptr == ' ' &&
              info.count && info.count <= 256,
          "场景分包数量无效");
  text.remove_prefix(static_cast<std::size_t>(count.ptr - text.data()) + 1);
  require(text.size() >= 64 && text.find_first_not_of("\r\n", 64) == text.npos, "清单摘要长度错误");
  for (auto& byte : info.digest) {
    unsigned value{};
    auto end = text.data() + 2;
    auto decoded = std::from_chars(text.data(), end, value, 16);
    require(decoded.ec == std::errc{} && decoded.ptr == end, "清单摘要格式错误");
    byte = static_cast<std::byte>(value);
    text.remove_prefix(2);
  }
  return info;
}

constexpr auto actor_material = caors::guid::literal("2eabbfde-551a-4fa1-b38f-dd82a09b5945");
struct selection {
  std::optional<scene::instance> instance;
  ecs::entity_id observer{}, light{};
  std::vector<ecs::entity_id> models;
  asset::ref<texture> sky;
};
void install_package(host& h, world& owner, const fs::path& folder) {
  auto& manager = h.app.project()->assets();
  auto [count, digest] = read_manifest(folder);
  auto manifest = read_file(folder / "assets.gnms", 8u << 20);
  std::vector<io::file_handle> files;
  files.reserve(count);
  constexpr std::size_t limit = 64u << 20;
#if GNEISS_HAS_NATIVE_IO
  auto directory = h.app.directory(fs::absolute(folder), limit);
  require(bool(directory), "场景分包目录无效");
#else
  std::size_t remaining = limit;
#endif
  for (unsigned i = 0; i < count; ++i) {
    auto name = "part-" + std::to_string(i) + ".gnpk";
#if GNEISS_HAS_NATIVE_IO
    auto file = h.await_asset(owner, directory->open(name));
    if (!file)
      throw std::runtime_error("无法打开场景分包 " + name);
    files.push_back(std::move(*file));
#else
    auto bytes = read_file(folder / name, remaining);
    remaining -= bytes.view().size();
    files.push_back(io::file_handle::memory(h.app.storage().state(), std::move(bytes)));
#endif
  }
  auto package = take(h.await_asset(owner, asset::package::open_set_async(
                                               std::move(manifest), digest, std::move(files))),
                      "场景分包校验失败");
  require(bool(manager.install_package(package)), "安装场景包失败");
}

selection load_scene(host& h, world& owner, caors::guid entry) {
  auto& manager = h.app.project()->assets();
  auto& entities = owner.entities();
  selection result;
  auto preview_view = [&] {
    result.observer = entities.create();
    result.light = entities.create();
    caors::transform eye, lamp;
    eye.translation.z = 3.6f;
    lamp.rotation = glm::angleAxis(-0.65f, caors::vec3{1, 0, 0});
    require(entities.install(result.observer, eye) &&
                entities.install(result.observer, extract::camera{}) &&
                entities.install(result.light, lamp) &&
                entities.install(result.light, extract::sun{5}),
            "无法创建预览视图");
  };
  auto instantiate = [&](auto source, const scene::graph& objects) {
    auto preparing = take(scene::prepared::instantiate_async(*h.app.project(), owner, source, 1),
                          "场景任务未接纳");
    result.instance = take(h.await_result(std::move(preparing)), "场景组件恢复失败");
    require(h.app.tick(std::chrono::milliseconds{0}) &&
                result.instance->status() == ecs::outcome::committed,
            "场景事务提交失败");
    for (const auto& object : objects) {
      if (!object.enabled)
        continue;
      auto id = result.instance->find(entities, object.address);
      require(bool(id), "场景对象失效");
      if (entities.version<extract::camera>(id)) {
        require(!result.observer, "场景有多个相机");
        result.observer = id;
      }
      if (entities.version<extract::sun>(id)) {
        require(!result.light, "场景有多个方向光");
        result.light = id;
      }
      if (entities.version<client_scene::environment>(id)) {
        require(result.sky.empty() &&
                    entities.inspect<client_scene::environment>(
                        id, [&](const auto& v) { result.sky = v.faces; }) &&
                    !result.sky.empty(),
                "场景环境纹理无效或重复");
      }
      bool embedded = bool(entities.version<client_scene::model>(id));
      bool linked = bool(entities.version<client_scene::mesh_instance>(id));
      bool native = bool(entities.version<mesh_renderer>(id));
      require(int(embedded) + int(linked) + int(native) <= 1, "模型重复声明表面");
      if (embedded || linked || native)
        result.models.push_back(id);
    }
  };
  auto source = asset::ref<scene::scene_asset>{entry};
  auto graph = h.await_asset(owner, manager.load_async(source, 1));
  if (graph) {
    instantiate(source, (*graph)->objects);
  } else {
    require(graph.error() == asset::error::type_mismatch, "目标 1 的场景图加载失败");
    auto ref = asset::ref<scene::prefab_asset>{entry};
    auto prefab = h.await_asset(owner, manager.load_async(ref, 1));
    if (prefab) {
      h.prefab = true;
      instantiate(ref, (*prefab)->objects);
      if (!result.observer && !result.light)
        preview_view();
    } else {
      require(prefab.error() == asset::error::type_mismatch, "目标 1 的预制体加载失败");
      auto old = take(h.await_asset(owner, manager.load_async(asset::ref<scene_record>{entry}, 1)),
                      "入口类型不支持");
      preview_view();
      auto model = entities.create();
      caors::transform pose;
      pose.rotation = glm::angleAxis(0.24f, caors::vec3{1, 0, 0});
      require(
          entities.install(model, pose) &&
              entities.install(
                  model, client_scene::model{old->geometry, {.08f, .65f, .82f}, .18f, .32f, .6f}),
          "无法创建旧场景预览");
      result.models.push_back(model);
    }
  }
  require(result.observer && result.light && !result.models.empty(), "场景缺少相机、方向光或模型");
  return result;
}

rd::post_filter filter(host& h, gpu::device& d, const gpu::shader_library& library,
                       rd::post_effect effect, gpu::texture_format format) {
  auto pending = take(rd::post_request::begin(d, library, effect, format), "创建后处理请求失败");
  return h.wait([&] { return pending.try_take(d); }, "后处理管线准备失败");
}

rd::forward_renderer renderer(host& h, gpu::device& d, const gpu::shader_library& library,
                              world& owner, asset::ref<texture> sky) {
  std::array<caors::vec3, 24> faces;
  if (sky.empty()) {
    faces.fill({0.03f, 0.055f, 0.105f});
  } else {
    auto& manager = h.app.project()->assets();
    auto version = take(h.await_asset(owner, manager.load_async(sky, 1)), "环境纹理加载失败");
    require(version->width == 2 && version->height == 12, "环境纹理需要 2×12 的六面条带");
    auto mip =
        take(h.await_asset(owner, manager.read_chunk_async(version, 1)), "环境纹理像素读取失败");
    auto rgba = mip.view();
    require(rgba.size() == faces.size() * 4, "环境纹理数据大小不符");
    for (std::size_t i = 0; i < faces.size(); ++i) {
      for (int channel = 0; channel < 3; ++channel)
        faces[i][channel] = std::to_integer<unsigned>(rgba[i * 4 + channel]) / 255.0f;
    }
  }
  auto baked = take(rd::environment_asset::bake(2, faces, 16), "环境光生成失败");
  rd::environment_request request(d, baked);
  auto map = h.wait([&] { return request.try_take(d); }, "环境光上传失败");
  auto tone = filter(h, d, library, rd::post_effect::tone_map, gpu::texture_format::rgba8_unorm);
  return take(rd::forward_renderer::create(d, library, tone, {map, 0.45f}),
              "创建 Forward 管线失败");
}

rd::material material_for(host& h, gpu::device& d, const gpu::shader_library& library,
                          const client_scene::model& m) {
  auto definition =
      take(rd::standard_surface::create(library, rd::forward_inputs::basic), "标准材质程序缺失");
  rd::material_instance item(definition);
  require(rd::standard_surface::apply(item, {.base_color = {m.color.x, m.color.y, m.color.z, 1},
                                             .metallic = m.metallic,
                                             .roughness = m.roughness})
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
#ifdef GNEISS_KNIGHT
  if (h.check_knights) {
    std::array<std::uint64_t, 2> pixels{};
    for (std::size_t y = 0; y < image.height; ++y)
      for (std::size_t x = 0; x < image.width; ++x) {
        auto& digest = pixels[x >= image.width / 2 ? 1 : 0];
        auto offset = (y * image.width + x) * 4;
        for (std::size_t c = 0; c < 3; ++c)
          digest = digest * 131 + std::to_integer<unsigned>(bytes[offset + c]);
      }
    require(pixels[0] != pixels[1] && pixels[0] != h.last_pixels[0] &&
                pixels[1] != h.last_pixels[1],
            "双角色画面未独立变化");
    h.last_pixels = pixels;
    ++h.checked_frames;
    return;
  }
#endif
  auto center = (std::size_t{image.height / 2} * image.width + image.width / 2) * 4;
  // 在相机中心线两侧按像素高度定位，窗口宽高比变化时仍落在三个模型内部。
  auto offset = std::size_t{image.height} * 3 / 8;
  require(offset < image.width / 2, "窗口验收画面过窄");
  auto rgb = [&](std::size_t index) {
    return std::array{std::to_integer<int>(bytes[index]), std::to_integer<int>(bytes[index + 1]),
                      std::to_integer<int>(bytes[index + 2])};
  };
  auto left = rgb(center - 4 * offset), middle = rgb(center), right = rgb(center + 4 * offset);
  std::printf("frame %ux%u RGB (%d,%d,%d) (%d,%d,%d) (%d,%d,%d)\n", image.width, image.height,
              left[0], left[1], left[2], middle[0], middle[1], middle[2], right[0], right[1],
              right[2]);
  auto tip = rgb(center + 4 * (h.prefab ? 0 : offset) + 4ull * image.width * (image.height / 10));
  if (h.prefab) {
    std::printf("prefab RGB (%d,%d,%d) (%d,%d,%d)\n", middle[0], middle[1], middle[2], tip[0],
                tip[1], tip[2]);
    // 验收夹具的父子平移相抵，青色主体居中，半透明下部与背景、主体均不同。
    require(middle[1] > middle[0] + 40 && middle[2] > middle[0] + 40 && middle[1] > left[1] + 40 &&
                middle[1] > right[1] + 40 && tip[2] + 20 < left[2] && tip[2] + 20 < right[2],
            "预制体层级或材质槽颜色不符");
    return;
  }
  require(left[0] > left[1] && left[1] > left[2] && middle[1] > middle[0] + 20 &&
              middle[2] > middle[0] + 20 && right[0] > right[2] && right[2] > right[1],
          "场景模型颜色或位置不符");
  // 右侧 GLB 的下部图元绑定琥珀色，中心图元保持玫红色。
  require(tip[0] > tip[1] && tip[1] > tip[2], "GLB 第二材质槽颜色不符");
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
bool present(host& h, gpu::device& d, gpu::swapchain& chain, granit::render_graph::execution& graph,
             bool verify) {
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
  if (verify) {
    require(sent.download.has_value(), "缺少窗口验收读回");
    verify_frame(h, h.wait([&] { return sent.download->status(); }, "窗口帧读回失败"));
  }
  return true;
}

struct stage {
  world& owner;
  service& graphics;
  render_bindings channels;
  service::binding channel;
  std::optional<extract::mesh_queue> packets;
  service::mesh_resources resources;
  selection selected;
  struct surface {
    rendering::material_watch watch;
    rendering::material_slot slot;
    bool reported{};
    surface(rendering::material_watch source, service& api) : watch(std::move(source)), slot(api) {}
  };
  struct local_surface {
    service::mesh_resources::target target;
    surface value;
    local_surface(service::mesh_resources::target t, rendering::material_watch source, service& api)
        : target(t), value(std::move(source), api) {}
  };
  using slot_key = std::pair<ecs::entity_id, std::size_t>;
  std::map<slot_key, local_surface> local;
  std::map<caors::guid, surface> shared;
  std::vector<rendering::material_slot::preparation> retired;
  ~stage() { drain(); }
  void drain() {
    // 即使窗口退出也须在设备和归档销毁前结束借用。退出期间不再发布结果。
    while (
        std::ranges::any_of(shared, [](auto& pair) { return pair.second.slot.preparing(); }) ||
        std::ranges::any_of(local, [](auto& pair) { return pair.second.value.slot.preparing(); }) ||
        std::ranges::any_of(retired, [](auto& task) { return !task.ready(); })) {
      runtime.root.poll();
      runtime.app.poll();
      SDL_Delay(1);
    }
  }
  host& runtime;
  const gpu::shader_library& shaders;
  bool streaming{};
  std::uint32_t first_mip{};
  bool detail_failed{};
  std::size_t detail_uploads{};
  std::uint64_t detail_read_bytes{}, detail_upload_bytes{};
  stage(host& h, world& w, service& api, selection data, gpu::device& device,
        const gpu::shader_library& library, bool stream = false)
      : owner(w), graphics(api), channels(*h.app.project(), api), selected(std::move(data)),
        runtime(h), shaders(library), streaming(stream), first_mip(stream ? 2u : 0u) {
    prepare_models(selected.models, device);
    channel = channels.attach(owner);
    require(bool(channel), "无法绑定渲染世界");
    packets.emplace(owner, channel, *graphics.applied(channel), selected.models);
  }
  void prepare_models(std::span<const ecs::entity_id> models, gpu::device& device) {
    auto& h = runtime;
    auto& library = shaders;
    auto& entities = owner.entities();
    auto& manager = h.app.project()->assets();
    for (auto id : models) {
      mesh_renderer_description m{};
      bool native = bool(entities.version<mesh_renderer>(id));
      if (entities.version<client_scene::model>(id)) {
        client_scene::model legacy{};
        require(entities.inspect<client_scene::model>(id, [&](const auto& v) { legacy = v; }),
                "内嵌模型无效");
        m.geometry = legacy.geometry;
        require(std::isfinite(legacy.spin), "转速无效");
        auto slot = take(caors::guid::v4(), "无法分配临时材质身份");
        m.surface = asset::ref<material>{slot};
        require(resources.materials.emplace(slot, material_for(h, device, library, legacy)).second,
                "内嵌材质身份重复");
      } else if (native) {
        require(
            entities.inspect<mesh_renderer>(
                id, [&](const auto& v) { m = ecs::component_traits<mesh_renderer>::capture(v); }),
            "网格组件无效");
      } else {
        require(entities.inspect<client_scene::mesh_instance>(
                    id, [&](const auto& v) { m = {v.geometry, v.surface, v.additional_surfaces}; }),
                "模型无效");
      }
      require(!m.surface.empty() && !m.geometry.empty(), "无效的模型资产引用");
      auto bind = [&](asset::ref<material> ref) {
        require(!ref.empty(), "材质槽引用为空");
        if (resources.materials.contains(ref.id()))
          return;
        auto handle = take(manager.acquire(ref, 1), "无法取得共享材质");
        auto& entry =
            shared
                .try_emplace(ref.id(),
                             rendering::material_watch{manager, std::move(handle), "surface"},
                             graphics)
                .first->second;
        entry.watch.request_mip(ref.id() == actor_material ? 0u : first_mip);
        // 首帧要求完整绑定。构造失败时 stage 的析构函数不会执行。
        try {
          h.wait(
              [&] {
                return entry.slot.refresh_surface(render_tasks(owner), entry.watch, shaders,
                                                  retired);
              },
              "准备材质绑定失败");
        } catch (...) {
          drain();
          throw;
        }
        resources.materials.emplace(ref.id(), entry.slot.current()->binding);
      };
      bind(m.surface);
      for (auto ref : m.additional_surfaces)
        bind(ref);
      if (!resources.contains(m.geometry.id())) {
        auto geometry =
            take(h.await_asset(owner, manager.load_async(m.geometry, 1)), "场景网格加载失败");
        auto levels = take(h.await_asset(owner, asset::load_lods(manager, geometry, {})),
                           "网格基础级读取失败");
        auto mesh =
            take(service::prepare_flat_mesh(levels, geometry.chunk_count() - 2), "网格基础级无效");
#ifdef GNEISS_KNIGHT
        if (runtime.skinned &&
            (m.surface.id() == actor_material ||
             m.geometry.id() == caors::guid::literal("1f2073ad-9811-4287-b836-bba3135a3597"))) {
          auto influences = knight::binding();
          mesh.skin.reserve(influences.size());
          for (auto& influence : influences)
            mesh.skin.push_back({influence.joints, influence.weights});
        }
#endif
        auto upload = graphics.upload(std::move(mesh));
        auto ready = h.wait([&] { return upload.poll(); }, "上传几何失败");
        // 楼梯在 14 个场景单位内请求精细级，最粗级始终存在。
        constexpr std::array distances{0.f, 14.f};
        auto count = geometry.chunk_count() - 1;
        require(count <= (streaming ? distances.size() : 1u) &&
                    resources.install(m.geometry.id(), std::move(ready),
                                      std::span{distances}.first(count)),
                "窗口样例不支持该网格级数");
      }
      auto check = [&](asset::ref<material> ref, std::size_t index) {
        auto issue =
            resources.check_layout(m.geometry.id(), index, resources.materials.at(ref.id()));
        require(issue != rd::forward_layout_issue::missing_tangent,
                "法线贴图需要有效切线，请提供作者切线或检查 UV0 和法线");
      };
      check(m.surface, 0);
      for (std::size_t i = 0; i < m.additional_surfaces.size(); ++i)
        check(m.additional_surfaces[i], i + 1);
      if (!native) {
        require(entities.install(id, std::move(m)), "安装模型材质失败");
        // 旧模型的内嵌转速只在入口读取，独立组件优先。
        if (!entities.version<client_scene::rotation_speed>(id)) {
          client_scene::rotation_speed speed{};
          auto read = [&](const auto& value) { speed.spin = value.spin; };
          require(entities.inspect<client_scene::mesh_instance>(id, read) ||
                      entities.inspect<client_scene::model>(id, read),
                  "读取旧模型转速失败");
          require(entities.install(id, speed), "安装模型转速失败");
        }
      }
    }
  }
  bool refresh(surface& entry, const rendering::material_slot::accepts& compatible) {
    auto result =
        entry.slot.refresh_surface(render_tasks(owner), entry.watch, shaders, retired, compatible);
    if (!result)
      return false;
    if (!*result) {
      if (!entry.reported)
        std::fputs(result->error() == rd::material_issue::incompatible
                       ? "材质与 Forward 或网格布局不兼容，沿用已有绑定\n"
                       : "材质更新失败，沿用已有绑定\n",
                   stderr);
      entry.reported = true;
      return false;
    }
    entry.reported = false;
    return true;
  }
  void stream(std::span<const service::mesh_level> desired, bool constrained) {
    if (!streaming)
      return;
    // 双区样本共用一套图集，使用可见楼梯的精细级需求驱动图集切换。
    // 地牢图集为 1024² RGBA8，预算包含当前绑定和待发布的完整链。
    constexpr auto atlas_bytes = [](std::size_t side) {
      std::size_t bytes{};
      for (; side; side /= 2)
        bytes += side * side * 4;
      return bytes;
    };
    constexpr auto full = atlas_bytes(1024);
    constexpr auto coarse = atlas_bytes(256);
    const std::size_t budget = constrained ? 5632u * 1024 : 6u << 20;
    std::size_t current{};
    for (const auto& [id, entry] : shared)
      if (id != actor_material)
        current += entry.slot.current()->texture_bytes;
    const bool fits = current == full || current <= budget - full;
    first_mip = desired.empty() || !fits ? 2u : 0u;
    for (auto& [id, entry] : shared)
      if (id != actor_material)
        entry.watch.request_mip(first_mip);
    if (desired.empty())
      detail_failed = false;
    if (detail_failed)
      return;
    // 图集升级时允许并行读取，等新绑定发布或失败后再启动精细顶点上传。
    const bool defer =
        first_mip == 0 && current == coarse &&
        std::ranges::none_of(shared, [](const auto& item) { return item.second.reported; });
    auto progress = graphics.stream_meshes(
        render_tasks(owner), runtime.app.project()->assets(), resources, desired,
        {1, defer ? 0u : 1u, desired.empty() ? 0u : 1u, 1u << 20, 1u << 20, 1u << 20, 2});
    // 每轮最多启动一次。uploads 还包括对在途任务的轮询，只有启动时才记字节。
    if (progress.upload_bytes)
      ++detail_uploads;
    detail_read_bytes += progress.read_bytes;
    detail_upload_bytes += progress.upload_bytes;
    if (!progress.changed.empty())
      packets->invalidate_resources();
    if (progress.failed) {
      detail_failed = true;
      std::fputs("精细网格加载失败，保留粗级\n", stderr);
    }
  }
  void refresh_shared() {
    std::optional<extract::scene> all;
    std::erase_if(retired, [](auto& task) { return task.ready(); });
    for (auto& [id, entry] : shared) {
      // 清除覆盖时也必须能回到共享绑定，因此检查包括被覆盖槽在内的所有使用者。
      auto compatible = [&](const rd::material& binding) {
        if (!all)
          all = extract::read(owner, selected.observer, selected.light, selected.models);
        if (!all)
          return false;
        for (const auto& pose : all->meshes) {
          const auto& refs = pose.resources;
          auto accepts = [&](auto ref, std::size_t index) {
            return ref.id() != id || resources.accepts(refs.geometry.id(), index, binding);
          };
          if (!accepts(refs.surface, 0))
            return false;
          for (std::size_t i = 0; i < refs.additional_surfaces.size(); ++i)
            if (!accepts(refs.additional_surfaces[i], i + 1))
              return false;
        }
        return true;
      };
      if (refresh(entry, compatible)) {
        resources.materials.at(id) = entry.slot.current()->binding;
        packets->invalidate_resources();
      }
    }
  }
  std::vector<service::slot_binding> bindings(const extract::scene& scene, rd::sync_point point) {
    std::vector<service::slot_binding> result;
    auto& assets = runtime.app.project()->assets();
    std::set<slot_key> active;
    for (const auto& pose : scene.meshes) {
      if (!pose.overrides)
        continue;
      for (const auto& [index, values] : *pose.overrides) {
        auto target = take(resources.slot(point, pose, index), "材质覆盖目标已失效");
        auto key = slot_key{pose.source, index};
        active.insert(key);
        auto it = local.find(key);
        if (it != local.end()) {
          auto old = it->second.target;
          old.renderer.revision = target.renderer.revision;
          if (old != target) {
            it->second.value.slot.retire(retired);
            local.erase(it);
            it = local.end();
          }
        }
        if (it == local.end()) {
          auto handle =
              take(assets.acquire(asset::ref<material>{target.material_id}, 1), "无法取得槽材质");
          it = local
                   .try_emplace(key, target,
                                rendering::material_watch{assets, std::move(handle), "surface"},
                                graphics)
                   .first;
          it->second.value.watch.sync(values);
        } else if (it->second.target != target) {
          it->second.value.watch.sync(values);
          it->second.target = target;
        }
        auto& entry = it->second.value;
        refresh(entry, [&](const rd::material& binding) {
          return resources.accepts(target.mesh_id, index, binding);
        });
        if (auto* current = entry.slot.current())
          result.push_back({target, current->binding});
      }
    }
    for (auto it = local.begin(); it != local.end();) {
      if (active.contains(it->first)) {
        ++it;
      } else {
        it->second.value.slot.retire(retired);
        it = local.erase(it);
      }
    }
    return result;
  }
#ifdef GNEISS_KNIGHT
  std::optional<knight::players> actors;
  double seconds{};
  ecs::entity_id left_actor{};
  std::array<std::optional<scene::instance>, 2> party;
  std::array<ecs::entity_id, 2> members{};
  void spawn_party(gpu::device& device) {
    if (!actors)
      actors.emplace();
    const auto first = party[0] ? 1u : 0u;
    auto& entities = owner.entities();
    auto source = asset::ref<scene::prefab_asset>{
        caors::guid::literal("6baac1ff-d3ed-4c9e-aee1-519748701b05")};
    for (std::size_t i = first; i < party.size(); ++i) {
      auto preparing =
          take(scene::prepared::instantiate_async(*runtime.app.project(), owner, source, 1),
               "角色请求未接纳");
      party[i].emplace(take(runtime.await_result(std::move(preparing)), "角色恢复失败"));
      require(runtime.app.tick(std::chrono::milliseconds{0}) &&
                  party[i]->status() == ecs::outcome::committed,
              "角色提交失败");
      auto roots = party[i]->authored_roots(entities);
      require(roots.size() == 1 && entities.version<mesh_renderer>(roots.front()),
              "角色根网格无效");
      members[i] = roots.front();
    }
    require(members[0] != members[1] && party[0]->id() != party[1]->id(), "角色身份重复");
    left_actor = members[0];
    auto added = std::span{members}.subspan(first);
    prepare_models(added, device);
    for (auto id : added) {
      packets->select(id, true);
      selected.models.push_back(id);
    }
  }
  caors::vec3 follow(std::size_t member) {
    caors::vec3 eye{};
    require(owner.entities().inspect<caors::transform>(
                members[member],
                [&](const auto& pose) {
                  eye = pose.translation + caors::vec3{0, 1.25f, member == 0 ? 4.f : 2.8f};
                }),
            "跟随的角色已失效");
    return eye;
  }
  void move_party(unsigned step) {
    auto& entities = owner.entities();
    if (step == 220 && party[1]) {
      packets->select(members[1], false);
      std::erase(selected.models, members[1]);
      require(party[1]->unload(entities), "第二个角色卸载失败");
      require(!entities.alive(members[1]) && entities.alive(members[0]), "角色实例未独立卸载");
      party[1].reset();
    }
    for (std::size_t i = 0; i < party.size(); ++i) {
      if (!party[i])
        continue;
      auto version = entities.version<caors::transform>(members[i]);
      caors::transform pose;
      pose.translation = {i == 0 ? -0.8f : 0.8f, 0.f,
                          -static_cast<float>(step <= 120 ? step : 240 - step) * 0.1f};
      if (step < 120)
        pose.rotation = glm::angleAxis(3.14159265f, caors::vec3{0, 1, 0});
      require(version && entities.replace(*version, pose), "角色移动失败");
    }
    seconds = static_cast<double>(step) / 24.0;
  }
  void animate(const extract::scene& scene, gpu::device& device) {
    using table = service::mesh_resources;
    require(party[0] || (scene.meshes.size() == 2 && resources.mesh_count() == 1),
            "骑士预制体需要两个共享网格实例");
    if (!left_actor)
      left_actor = scene.meshes[0].world[3][0] < scene.meshes[1].world[3][0]
                       ? scene.meshes[0].source
                       : scene.meshes[1].source;
    auto poses = actors->sample(seconds, bool(party[0]), !party[0] || bool(party[1]));
    std::map<ecs::entity_id, table::deformation> next;
    std::array<ecs::entity_id, 2> ids{};
    for (const auto& item : scene.meshes) {
      if (party[0] && item.source != members[0] && item.source != members[1])
        continue;
      auto binding = resources.slot(packets->front()->base, item, 0);
      require(binding &&
                  binding->mesh_id ==
                      (party[0] ? caors::guid::literal("cce61959-f985-4a98-9111-7ee35f33e7c4")
                                : caors::guid::literal("1f2073ad-9811-4287-b836-bba3135a3597")),
              "骑士网格与绑定不符");
      const auto index = item.source == left_actor ? 0u : 1u;
      require(!ids[index], "角色重复绑定");
      ids[index] = item.source;
      next.emplace(item.source, table::deformation{*binding, {}, poses[index].radius});
    }
    const auto count = party[0] && !party[1] ? 1u : 2u;
    require(ids[0] && next.size() == count, "角色变形数量不符");
    // 按角色顺序提交，避免依赖场景遍历顺序。整批成功后再替换上一帧。
    const std::array<rd::palette_matrices, 2> batch{poses[0].matrices, poses[1].matrices};
    auto request = take(rd::palette_batch_request::begin(device, std::span{batch}.first(count)),
                        "创建关节矩阵批次失败");
    auto palettes = runtime.wait([&] { return request.try_take(device); }, "批量上传关节矩阵失败");
    require(palettes.size() == count, "返回姿态数量不符");
    for (std::size_t i = 0; i < count; ++i) {
      require(palettes[i].size() == batch[i].size(), "关节矩阵数量不符");
      next.at(ids[i]).palette = std::move(palettes[i]);
    }
    resources.deformed.swap(next);
  }
#endif
  service::observation update(gpu::pixel_extent extent, float delta, gpu::device& device) {
    (void)device;
    auto& entities = owner.entities();
    for (auto id : selected.models) {
      float spin{};
      auto read_spin = [&](const auto& m) { spin = m.spin; };
      if (!entities.inspect<client_scene::rotation_speed>(id, read_spin))
        continue;
      require(std::isfinite(spin), "转速无效");
      if (!spin)
        continue;
      caors::transform pose;
      auto version = entities.version<caors::transform>(id);
      require(version && entities.inspect<caors::transform>(id, [&](const auto& v) { pose = v; }),
              "模型缺少姿态");
      pose.rotation =
          glm::normalize(pose.rotation * glm::angleAxis(delta * spin, caors::vec3{0, 1, 0}));
      require(entities.replace(*version, pose), "更新场景姿态失败");
    }
    require(entities.propagate(), "场景姿态传播失败");
    refresh_shared();
#ifdef GNEISS_KNIGHT
    if (actors)
      packets->invalidate_resources();
#endif
    if (!local.empty())
      packets->invalidate_resources();
    require(packets->capture(owner, selected.observer, selected.light), "提取场景失败");
    auto* scene = &packets->front()->values;
#ifdef GNEISS_KNIGHT
    if (actors)
      animate(*scene, device);
#endif
    auto slots = bindings(*scene, packets->front()->base);
    const auto& projection = scene->projection;
    service::observation view{
        1,
        extent,
        {scene->eye, scene->forward, scene->up, projection.near_distance, projection.far_distance,
         projection.vertical_fov, projection.orthographic_height},
        {scene->direction, scene->light.lux, scene->light.color},
        {.resolution = 1024, .cascade_count = 1, .distance = 6, .depth_bias = 0.004f},
        {}};
    require(packets->apply(graphics, resources, slots), "应用网格变更失败");
    return view;
  }
};

// 离屏视图每次只推进一步。主窗口无需轮询等待这条路径的准备、录制或读回。
class debug_preview {
  static constexpr std::uint64_t id = 2;
  ecs::entity_id camera_{};
  gpu::pixel_extent size_{};
  std::uint64_t started_{};
  std::optional<granit::render_graph::execution> graph_;
  std::optional<gpu::readback> download_;
  unsigned completed_{};
  bool dungeon_{};
  std::vector<service::mesh_level> demand_;

  void verify(const gpu::readback_data& image, bool prefab) const {
    const auto bytes = image.bytes.view();
    require(image.width == size_.width && image.height == size_.height &&
                bytes.size() == 4ull * image.width * image.height,
            "离屏预览目标尺寸不符");
    auto center = (std::size_t{image.height / 2} * image.width + image.width / 2) * 4;
    auto left = center - 4 * (std::size_t{image.height} * 3 / 8);
    auto color = [&](std::size_t offset) { return std::to_integer<int>(bytes[offset]); };
    std::printf("debug %ux%u left=(%d,%d,%d) center=(%d,%d,%d)\n", image.width, image.height,
                color(left), color(left + 1), color(left + 2), color(center), color(center + 1),
                color(center + 2));
    if (dungeon_) {
      bool varied = false;
      for (std::size_t i = 4; i < bytes.size(); i += 4)
        if (std::abs(color(i) - color(0)) > 10) {
          varied = true;
          break;
        }
      require(varied, "地牢预览缺少可辨识画面");
      return;
    }
    // 预览相机右移，青色主体应从窗口中央移至预览左侧。
    require(color(left + 1) > color(left) + 20 && color(left + 2) > color(left) + 20,
            "离屏相机未看到左侧青色主体");
    if (prefab)
      require(color(left + 1) > color(center + 1) + 40, "离屏预制体背景不符");
    else
      require(color(center) > color(center + 2) && color(center + 2) > color(center + 1),
              "离屏相机未对准右侧晶体");
  }

public:
  explicit debug_preview(stage& scene, bool dungeon = false) : dungeon_(dungeon) {
    auto& data = scene.owner.entities();
    camera_ = data.create(data.group(scene.selected.observer));
    caors::transform offset;
    if (dungeon_)
      offset.translation = {0.f, 1.85f, -6.6f};
    else
      offset.translation.x = scene.runtime.prefab ? 1.475f : 1.85f;
    require(data.install(camera_, offset) && data.install(camera_, extract::camera{}) &&
                (dungeon_ || data.reparent(camera_, scene.selected.observer)),
            "创建调试相机失败");
  }
  bool done() const { return completed_ == 2; }
  void close(stage& scene, gpu::device& device, const rd::forward_renderer& renderer,
             const service::observation& main, std::uint64_t frame, unsigned step) {
    // 排空期间主帧号不再递增，不能在这里启动新一轮预览或等待主帧推进。
    require(done() || (completed_ == 1 && started_ && frame - started_ >= 2),
            "关闭前未按路线生成两次低频预览");
    while (!done()) {
      scene.runtime.pump();
      advance(scene, device, renderer, main, frame, step);
      SDL_Delay(1);
    }
    require(scene.owner.entities().destroy(camera_), "地牢预览相机释放失败");
  }
  const auto& demand() const { return demand_; }
  void advance(stage& scene, gpu::device& device, const rd::forward_renderer& renderer,
               const service::observation& main, std::uint64_t frame, unsigned step = 0) {
    if (done() || (dungeon_ && step < (completed_ ? 126u : 40u)))
      return;
    auto& graphics = scene.graphics;
    auto& h = scene.runtime;
    if (!started_) {
      auto pose = extract::read(scene.owner, camera_, scene.selected.light, {});
      require(bool(pose), "调试相机尚未提交");
      auto view = main;
      view.id = id;
      if (dungeon_)
        view.shadows.resolution = 256;
      size_ = completed_ ? gpu::pixel_extent{192, 128} : gpu::pixel_extent{128, 96};
      view.extent = size_;
      const auto& lens = pose->projection;
      view.camera = {pose->eye,
                     pose->forward,
                     pose->up,
                     lens.near_distance,
                     lens.far_distance,
                     lens.vertical_fov,
                     lens.orthographic_height};
#ifdef GNEISS_KNIGHT
      if (scene.party[1])
        view.camera.eye = scene.follow(1);
#endif
      demand_ = take(graphics.begin_forward(scene.channel, view, renderer), "准备离屏视图失败");
      started_ = frame;
      return;
    }
    if (download_) {
      auto image = download_->status();
      if (!image)
        return;
      verify(take(std::move(*image), "离屏读回失败"), h.prefab);
      download_.reset();
      graph_.reset();
      require(graphics.release_view(scene.channel, id), "释放调试视图失败");
      ++completed_;
      if (done() && !dungeon_)
        require(scene.owner.entities().destroy(camera_), "释放调试相机失败");
      started_ = 0;
      return;
    }
    // 保留旧视图跨过两个已呈现帧，再消费其配方。
    if (frame - started_ < 2)
      return;
    if (!graph_) {
      auto result = graphics.take_forward(scene.channel, id);
      if (!result)
        return;
      auto recipe = take(std::move(*result), "离屏视图配方失败");
      auto copy = take(h.preview->apply(recipe.color), "离屏颜色转换失败");
      recipe.definition.add(rd::requirement::required, [copy](const auto&) { return copy; });
      recipe.definition.add_texture_readback("Gneiss.Debug", copy.color());
      auto pipeline = take(recipe.definition.instantiate(device), "离屏管线失败");
      auto built = take(pipeline.build(device, {started_, id, completed_ + 1u, size_.width,
                                                size_.height, gpu::texture_format::rgba16_float}),
                        "离屏图构建失败");
      graph_.emplace(std::move(built.plan));
      take(graph_->begin(device), "离屏图录制失败");
    }
    if (!take(graph_->poll(device), "离屏图推进失败"))
      return;
    auto sent = take(graph_->submit(device), "离屏提交失败");
    if (sent.retry_after_poll())
      return;
    require(sent.accepted() && sent.download.has_value(), "设备拒绝离屏读回");
    download_ = std::move(sent.download);
  }
};

bool draw(host& h, gpu::device& device, gpu::swapchain& chain, stage& scene,
          const rd::forward_renderer& forward, const rd::post_filter& encode,
          const service::observation& view, std::uint64_t frame, debug_preview* preview = nullptr,
          unsigned step = 0) {
  auto desired =
      take(scene.graphics.begin_forward(scene.channel, view, forward), "准备 Forward 视图失败");
  auto recipe = h.wait([&] { return scene.graphics.take_forward(scene.channel, view.id); },
                       "生成 Forward 绘制失败");
  const bool verify = h.preview && !preview;
  if (verify) {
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
  if (!present(h, device, chain, graph, verify))
    return false;
  const bool constrained = preview && step < 80;
  if (preview) {
    preview->advance(scene, device, forward, view, frame, step);
    const auto& extra = preview->demand();
    if (step == 60 || step == 110 || step == 180)
      std::printf("views step=%u main=%zu preview=%zu constrained=%d\n", step, desired.size(),
                  extra.size(), int(constrained));
    // 低频视图在两次绘制间持续需要上一次的级别。由服务按版本和级别去重。
    desired.insert(desired.end(), extra.begin(), extra.end());
  }
  scene.stream(desired, constrained);
  return true;
}

// 使用同一分包重建独立 World。先验证旧绑定的结构变化，候选首帧可用后再撤销旧绑定。
void verify_switch(host& h, stage& scene, gpu::device& device, gpu::swapchain& chain,
                   const gpu::shader_library& library, caors::guid entry, gpu::pixel_extent extent,
                   const rd::post_filter& encode, std::uint64_t& frame) {
  auto& data = scene.owner.entities();
  auto& graphics = scene.graphics;
  const auto& selection = scene.selected;
  auto poses = extract::read(scene.owner, selection.observer, selection.light, selection.models);
  require(poses && poses->meshes.size() >= 2, "窗口切换验收缺少模型");
  auto first = poses->meshes.front().source;
  auto pivot = data.create(data.group(first));
  caors::transform moved;
  moved.translation.y = .25f;
  require(data.install(pivot, moved) && data.reparent(first, pivot), "移动模型父节点失败");
  auto prior = poses->meshes.front().renderer;
  auto next = poses->meshes.front().resources;
  next.surface = poses->meshes[1].resources.surface;
  require(next.surface.id() != poses->meshes.front().resources.surface.id(), "换版材质必须不同");
  if (data.version<mesh_renderer>(first)) {
    mesh_renderer replacement;
    require(data.inspect<mesh_renderer>(first, [&](const auto& value) { replacement = value; }),
            "读取模型失败");
    replacement.surface = take(h.app.project()->assets().acquire(next.surface, 1), "材质换版失败");
    require(data.remove<mesh_renderer>(first) && data.install(first, std::move(replacement)),
            "重装网格失败");
  } else {
    require(data.remove<mesh_renderer_description>(first) && data.install(first, next),
            "重装网格描述失败");
  }
  auto old =
      take(graphics.begin_pick(scene.channel, 1, {extent.width / 2, extent.height / 2}, library),
           "切换前发起拾取失败");
  scene.update(extent, 0, device);
  auto after = extract::read(scene.owner, selection.observer, selection.light, {&first, 1});
  require(after && after->meshes.front().renderer.instance != prior.instance &&
              after->meshes.front().resources.surface.id() == next.surface.id() &&
              after->meshes.front().world != poses->meshes.front().world,
          "旧场景未提交父级或材质变化");
  auto* candidate = h.app.project()->create_world();
  require(candidate != nullptr, "创建候选 World 失败");
  stage replacement(h, *candidate, graphics, load_scene(h, *candidate, entry), device, library);
  auto renderer_for_new = renderer(h, device, library, *candidate, replacement.selected.sky);
  auto view = replacement.update(extent, 0, device);
  require(draw(h, device, chain, replacement, renderer_for_new, encode, view, ++frame),
          "候选场景未能呈现");
  scene.packets->close();
  require(scene.channels.detach(scene.owner), "解绑旧场景失败");
  auto result = graphics.take_pick(old);
  require(result && !*result && result->error() == rd::pick_issue::stale_object,
          "旧拾取在场景切换后仍可交付");
  replacement.packets->close();
  require(replacement.channels.detach(*candidate), "解绑新场景失败");
  if (replacement.selected.instance)
    require(replacement.selected.instance->unload(candidate->entities()), "新场景卸载失败");
  candidate->request_stop();
  std::puts("CLIENT_SWITCH_OK");
}

// 按成功呈现的帧序号采样。最小化和交换链重建期间重试同一位置。
struct route_probe {
  unsigned half{120};
  clock_type::time_point start{clock_type::now()};
  unsigned step{};
  std::uint64_t resources{}, staging{};

  void move(ecs::entity_store& entities, ecs::entity_id observer) const {
    auto version = entities.version<caors::transform>(observer);
    caors::transform eye;
    const auto distance = step <= half ? step : 2 * half - step;
    eye.translation = {0.f, 1.85f, 5.4f - static_cast<float>(distance) / 10.f};
    require(version && entities.replace(*version, eye), "更新路线相机失败");
  }

  std::vector<double> durations;
  bool presented(gpu::device& device, std::size_t models, float eye_z,
                 clock_type::time_point begin) {
    durations.push_back(
        std::chrono::duration<double, std::milli>(clock_type::now() - begin).count());
    auto usage = take(device.memory_usage(), "读取设备内存统计失败");
    resources = std::max(resources, usage.resources.logical);
    staging = std::max(staging, usage.staging.backing);
    if (step % half == 0) {
      auto elapsed = std::chrono::duration<double, std::milli>(clock_type::now() - start);
      std::printf("route=%s step=%u models=%zu eye_z=%.2f elapsed_ms=%.2f peak_logical_bytes=%llu "
                  "peak_staging_backing=%llu\n",
                  step == half && half == 120 ? "B" : "A", step, models, eye_z, elapsed.count(),
                  static_cast<unsigned long long>(resources),
                  static_cast<unsigned long long>(staging));
      std::printf("memory step=%u logical=%llu backing=%llu physical=%s\n", step,
                  static_cast<unsigned long long>(usage.resources.logical),
                  static_cast<unsigned long long>(usage.resources.backing),
                  usage.resources.actual_physical
                      ? std::to_string(*usage.resources.actual_physical).c_str()
                      : "unknown");
      std::fflush(stdout);
    }
    if (step++ != 2 * half)
      return false;
    std::sort(durations.begin(), durations.end());
    std::printf("presented=%zu work_ms_p50=%.2f work_ms_p95=%.2f work_ms_max=%.2f in_flight=%llu "
                "staging_in_flight=%llu\n",
                durations.size(), durations[durations.size() / 2],
                durations[durations.size() * 95 / 100], durations.back(),
                static_cast<unsigned long long>(usage.resources.in_flight),
                static_cast<unsigned long long>(usage.staging.in_flight));
    return true;
  }
};

// 相机和方向光常驻。两个分区共享材质和几何，但各自持有独立的实例组。
struct zone_route {
  using request = caors::join_handle<asset::result<asset::snapshot<scene::prefab_asset>>>;
  std::array<caors::guid, 2> assets;
  std::array<std::optional<scene::instance>, 2> active;
  std::optional<request> loading;
  unsigned next_step{};

  void enter(stage& current, gpu::device& device, unsigned index) {
    auto& h = current.runtime;
    auto& data = current.owner.entities();
    auto result = h.await_result(std::move(*loading));
    loading.reset();
    if (!result) {
      verify(current, next_step - 1);
      throw std::runtime_error("分区组件恢复失败");
    }
    // 预取只取得资产快照。确认进入后才允许向 World 排入结构事务。
    auto preparing = take(
        scene::prepared::instantiate_async(*h.app.project(), current.owner, result->reference(), 1),
        "分区实例请求未接纳");
    auto incoming = take(h.await_result(std::move(preparing)), "分区实例恢复失败");
    require(h.app.tick(std::chrono::milliseconds{0}) &&
                incoming.status() == ecs::outcome::committed,
            "分区实例提交失败");
    auto nodes = incoming.authored_roots(data);
    std::vector<ecs::entity_id> models;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
      auto id = nodes[i];
      require(data.group(id) == incoming.id(), "分区对象归属错误");
      if (data.version<mesh_renderer>(id))
        models.push_back(id);
      auto children = data.children(id);
      nodes.insert(nodes.end(), children.begin(), children.end());
    }
    require(!models.empty() && active[1 - index] && active[1 - index]->id() != incoming.id(),
            "分区模型为空或实例身份冲突");
    // 完整准备后再修改提取集合，加载期间原区域仍保留在渲染场景中。
    current.prepare_models(models, device);
    for (auto id : models)
      current.packets->select(id, true);
    auto& selected = current.selected.models;
    selected.insert(selected.end(), models.begin(), models.end());
    active[index].emplace(std::move(incoming));
  }

  void leave(stage& current, unsigned index) {
    auto& data = current.owner.entities();
    auto& models = current.selected.models;
    std::set<caors::guid> retained, removed;
    std::vector<ecs::entity_id> leaving;
    for (auto id : models) {
      const bool retire = data.group(id) == active[index]->id();
      if (retire)
        leaving.push_back(id);
      require(data.inspect<mesh_renderer>(
                  id,
                  [&](const auto& m) {
                    (retire ? removed : retained).insert(m.geometry.reference().id());
                  }),
              "分区网格失效");
    }
    require(!leaving.empty() && !retained.empty() && active[index]->unload(data), "分区卸载失败");
    active[index].reset();
    for (auto id : leaving) {
      require(!data.alive(id), "分区卸载后旧实体仍存活");
      current.packets->select(id, false);
    }
    std::erase_if(models, [&](auto id) { return !data.alive(id); });
    for (auto id : removed)
      if (!retained.contains(id))
        require(current.resources.remove(id), "分区网格撤销失败");
    require(current.resources.mesh_count() == retained.size(), "分区网格未完全撤销");
  }

  // 按呈现步触发一次，交换链重试不重复发起任务。
  void advance(stage& current, gpu::device& device, unsigned step, bool turnback) {
    if (step != next_step)
      return;
    ++next_step;
    if (step == 1 || step == 116) {
      auto id = assets[step == 1 ? 1 : 0];
      auto& manager = current.runtime.app.project()->assets();
      loading.emplace(
          take(current.owner.spawn(manager.load_async(asset::ref<scene::prefab_asset>{id}, 1)),
               "分区预取未接纳"));
    } else if (turnback && step == 8) {
      // 仅撤销此观察者。已完成的结果直接丢弃，共享读取由资产管理器收尾。
      if (!loading->ready())
        (void)loading->request_cancel();
      loading.reset();
      std::puts("zones turnback=8");
    } else if (step == 20 || step == 125) {
      enter(current, device, step == 20 ? 1 : 0);
    } else if (step == 115 || step == 220) {
      leave(current, step == 115 ? 0 : 1);
    }
  }

  void verify(stage& current, unsigned step, bool views = false) const {
    if (!(views && (step == 60 || step == 210)) && step != 0 && step != 16 && step != 20 &&
        step != 115 && step != 125 && step != 180 && step != 220 && step != 240)
      return;
    auto snapshot = take(current.graphics.publish(current.channel), "分区快照发布失败");
    require(snapshot.objects().size() == current.selected.models.size(), "分区快照模型数不符");
    std::size_t fine{}, bytes{};
    for (const auto& object : snapshot.objects()) {
      auto& levels = object.value.levels;
      if (levels.size() > 1 && levels.front().resident)
        ++fine;
    }
    for (const auto& [id, entry] : current.shared)
      if (id != actor_material)
        bytes += entry.slot.current()->texture_bytes;
#ifdef GNEISS_KNIGHT
    if (current.party[0]) {
      auto actors = step < 220 ? 2u : 1u;
      auto rooms = step < 20 || (step >= 115 && step < 125) || step >= 220 ? 1u : 2u;
      require(current.resources.deformed.size() == actors &&
                  snapshot.objects().size() == rooms * 23 + actors &&
                  current.resources.mesh_count() == (rooms == 1 ? 6u : 8u),
              "跨区角色或共享资源数量错误");
      require(current.resources.deformed.contains(current.members[0]) &&
                  current.resources.deformed.contains(current.members[1]) == (actors == 2),
              "角色提交身份错误");
      std::printf("journey step=%u actors=%u rooms=%u\n", step, actors, rooms);
    }
#endif
    std::printf("stream step=%u fine=%zu texture_bytes=%zu\n", step, fine, bytes);
    std::printf("details step=%u uploads=%zu read_bytes=%llu upload_bytes=%llu\n", step,
                current.detail_uploads, static_cast<unsigned long long>(current.detail_read_bytes),
                static_cast<unsigned long long>(current.detail_upload_bytes));
    std::printf("zones step=%u objects=%zu meshes=%zu\n", step, snapshot.objects().size(),
                current.resources.mesh_count());
  }
};

enum class playback {
  journey,
  stress,
  knights,
  knight_test,
  interactive,
  smoke_test,
  route_test,
  views,
  turnback
};

void run(host& h, const fs::path& folder, caors::guid entry, playback mode, caors::guid second) {
  const bool turnback = mode == playback::turnback;
  const bool journey = mode == playback::journey || mode == playback::stress;
#ifdef GNEISS_KNIGHT
  unsigned lap = 1;
#endif
  const bool views = journey || mode == playback::views;
  const bool route = views || mode == playback::route_test || turnback;
  const bool smoke = mode == playback::smoke_test;
  route_probe probe;
  if (turnback)
    probe.half = 8;
  auto* owner = h.app.project()->create_world();
  require(owner != nullptr, "创建 World 失败");
  install_package(h, *owner, folder);
  auto data = load_scene(h, *owner, entry);
  require(!route || h.prefab, "固定路线需要预制体");
  auto surface = take(sdl::create_surface(h.root, h.window), "SDL 窗口不支持 Vulkan Surface");
  const std::array targets{surface.ref()};
  auto opening = h.root.request_device({.required_surfaces = targets});
  auto device = h.wait([&] { return opening.try_take(); }, "未找到支持当前窗口的 Vulkan 设备");
  service graphics(device);
  auto library =
      take(gpu::shader_library::load_archive(gneiss_standard::archive()), "标准 Shader 归档无效");
#ifdef GNEISS_KNIGHT
  h.check_knights = mode == playback::knight_test;
  h.skinned = journey || h.check_knights || mode == playback::knights;
#endif
  if (smoke || views || mode == playback::knight_test) {
    h.preview =
        filter(h, device, library, rd::post_effect::encode_srgb, gpu::texture_format::rgba8_unorm);
  }
  stage scene(h, *owner, graphics, std::move(data), device, library, bool(second));
#ifdef GNEISS_KNIGHT
  if (journey)
    scene.spawn_party(device);
  if (mode == playback::knights || h.check_knights)
    scene.actors.emplace();
#endif
  std::optional<zone_route> zones;
  if (second) {
    zones.emplace();
    zones->assets = {entry, second};
    zones->active[0] = std::exchange(scene.selected.instance, std::nullopt);
  }
  if (smoke)
    std::printf("surface_defaults=%llu\n",
                static_cast<unsigned long long>(graphics.material_allocations().surface_defaults));
  auto forward = renderer(h, device, library, *owner, scene.selected.sky);
  std::optional<debug_preview> debug;
  if (smoke || views)
    debug.emplace(scene, views);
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
  std::optional<service::pick> picking;
  bool checked_pick = false;
  auto last = clock_type::now();

  for (;;) {
    h.pump();
    auto pixels = h.pixels();
    if (std::exchange(h.mapping_changed, false) || !pixels.width || outdated) {
      picking.reset();
      h.click.reset();
    }
    if (!pixels.width) {
      SDL_Delay(16);
      last = clock_type::now();
      continue;
    }
    if (outdated || pixels.width != requested.width || pixels.height != requested.height ||
        chain.state() == gpu::target_state::outdated) {
      picking.reset();
      h.click.reset();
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

    if (zones)
      zones->advance(scene, device, probe.step, turnback);
    if (route && !journey)
      probe.move(owner->entities(), scene.selected.observer);
#ifdef GNEISS_KNIGHT
    if (journey)
      scene.move_party(probe.step);
    else if (scene.actors)
      scene.seconds = h.check_knights ? static_cast<double>(shown) / 24.0 : scene.seconds + delta;
#endif
    auto view = scene.update(actual.pixels, static_cast<float>(delta), device);
#ifdef GNEISS_KNIGHT
    if (journey)
      view.camera.eye = scene.follow(0);
#endif
    if (views && debug && probe.step == 190) {
      debug->close(scene, device, forward, view, frame, probe.step);
      debug.reset();
      h.preview.reset();
    }
    if (!draw(h, device, chain, scene, forward, encode, view, ++frame,
              views && debug ? &*debug : nullptr, probe.step)) {
      outdated = true;
      continue;
    }
#ifdef GNEISS_KNIGHT
    if (h.check_knights && ++shown == 48) {
      require(h.checked_frames == shown, "窗口验证帧数不符");
      break;
    }
#endif
    if (zones)
      zones->verify(scene, probe.step, views);
    if (route) {
      if (probe.presented(device, scene.selected.models.size(), view.camera.eye.z, now)) {
#ifdef GNEISS_KNIGHT
        if (mode == playback::stress) {
          std::printf("journey lap=%u\n", lap);
          if (lap++ < 3) {
            require(!debug && !scene.party[1] && zones->active[0] && !zones->active[1],
                    "新一轮仍有旧分区或角色");
            auto retired = scene.members[1];
            require(!zones->loading && zones->next_step == probe.step, "分区切换尚未完成");
            zones->next_step = 0;
            probe = route_probe{};
            scene.spawn_party(device);
            require(scene.members[1] != retired && !owner->entities().alive(retired),
                    "角色重建后旧身份仍有效");
            h.preview = filter(h, device, library, rd::post_effect::encode_srgb,
                               gpu::texture_format::rgba8_unorm);
            debug.emplace(scene, true);
            continue;
          }
          // 保留未取回的拾取请求，验证解绑后旧视图的结果失效。
          auto pending = graphics.begin_pick(
              scene.channel, view.id, {view.extent.width / 2, view.extent.height / 2}, library);
          require(bool(pending), "退出前发起拾取失败");
          picking.emplace(std::move(*pending));
        }
#endif
        break;
      }
      auto remaining = std::chrono::milliseconds(33) - (clock_type::now() - now);
      if (remaining > clock_type::duration::zero())
        SDL_Delay(static_cast<Uint32>(
            std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count()));
    }
    // 仅接收与已呈现目标匹配的点击。新点击撤销旧请求，停止轮询不阻塞下一帧。
    if (!h.mapping_changed) {
      if (smoke && resized && !picking && !checked_pick)
        h.click = rd::pick_point{view.extent.width / 2, view.extent.height / 2};
      if (auto pixel = std::exchange(h.click, {})) {
        picking.reset();
        auto request = graphics.begin_pick(scene.channel, view.id, *pixel, library);
        if (request)
          picking.emplace(std::move(*request));
        else
          require(!smoke, "发起拾取失败");
      }
      if (picking) {
        if (auto result = graphics.take_pick(*picking)) {
          picking.reset();
          if (*result) {
            bool hit = false;
            if (auto picked = **result) {
              auto& entities = owner->entities();
              auto current = entities.version<mesh_renderer>(picked->entity);
              if (!current)
                current = entities.version<mesh_renderer_description>(picked->entity);
              hit = current && current->instance == picked->instance;
              require(!smoke || hit, "拾取命中已失效的对象");
              if (!hit)
                continue;
            }
            if (!smoke)
              SDL_SetWindowTitle(h.window, hit ? "Gneiss · 已选中网格" : "Gneiss");
            checked_pick = true;
          } else
            require(!smoke, "读取拾取结果失败");
        }
      }
    }
    if (smoke) {
      ++shown;
      debug->advance(scene, device, forward, view, frame);
      if (shown == 1) {
        require(SDL_SetWindowSize(h.window, 720, 480), "请求窗口缩放失败");
      } else if (resized && checked_pick && debug->done()) {
        break;
      }
    }
  }
  if (smoke && !h.prefab && entry == sample_id)
    verify_switch(h, scene, device, chain, library, entry, actual.pixels, encode, frame);
  else {
    scene.packets->close();
    require(scene.channels.detach(*owner), "解绑 World 失败");
    if (mode == playback::stress) {
      require(picking.has_value(), "压力测试未完成退出拾取");
      auto stale = graphics.take_pick(*picking);
      require(stale && !*stale && stale->error() == rd::pick_issue::stale_object,
              "旧拾取未随场景解绑失效");
    }
  }
#ifdef GNEISS_KNIGHT
  for (auto& actor : scene.party)
    if (actor)
      require(actor->unload(owner->entities()), "角色退出卸载失败");
#endif
  if (zones)
    for (auto& instance : zones->active)
      if (instance)
        require(instance->unload(owner->entities()), "分区退出卸载失败");
  if (scene.selected.instance)
    require(scene.selected.instance->unload(owner->entities()), "场景卸载失败");
}

int client(const fs::path& folder, caors::guid entry, playback mode, caors::guid second,
           const char* capture) {
  const bool smoke = mode == playback::smoke_test;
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
    require(app.start(client_scene::register_types) == start_result::ready, "应用启动失败");
    host h{app, root, window.get(), capture, {}};
    run(h, folder, entry, mode, second);
  } catch (const quit&) {
    if (smoke || mode == playback::knight_test || mode == playback::journey ||
        mode == playback::stress) {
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
#if GNEISS_HAS_NATIVE_IO
  require(!app.native_close_failed(), "场景分包关闭失败");
#endif
  if (smoke && status == 0) {
    std::puts("CLIENT_OK");
  }
  return status;
}
}

int main(int argc, char** argv) {
  SDL_SetMainReady();
  bool smoke = (argc >= 2 && argc <= 4) && std::string_view{argv[1]} == "--smoke";
  bool turnback = argc == 5 && std::string_view{argv[1]} == "--turnback";
  bool views = argc == 5 && std::string_view{argv[1]} == "--views";
  bool journey = false, stress = false;
#ifdef GNEISS_KNIGHT
  stress = argc == 5 && std::string_view{argv[1]} == "--journey-stress";
  journey = stress || (argc == 5 && std::string_view{argv[1]} == "--journey");
#endif
  bool zones =
      journey || views || turnback || (argc == 5 && std::string_view{argv[1]} == "--zones");
  bool route = zones || (argc == 4 && std::string_view{argv[1]} == "--route");
  caors::guid second{};
  if (zones) {
    auto parsed = caors::guid::parse(argv[4]);
    if (!parsed || parsed->is_nil())
      return 2;
    second = *parsed;
  }
  auto entry = sample_id;
  bool knights = false, knight_test = false;
#ifdef GNEISS_KNIGHT
  knights = argc == 4 && std::string_view{argv[1]} == "--knight";
  knight_test = argc == 4 && std::string_view{argv[1]} == "--knight-test";
#endif
  bool external = knights || knight_test || route || argc == (smoke ? 4 : 3);
  if (external) {
    auto parsed = caors::guid::parse(argv[zones ? 3 : argc - 1]);
    if (!parsed || parsed->is_nil()) {
      return 2;
    }
    entry = *parsed;
  } else if (argc != 1 && !smoke) {
    std::fputs("用法 gneiss_client [--smoke [预览.png] | [--smoke|--route] 分包目录 "
               "场景或预制体GUID | --zones|--views|--turnback 分包目录 A预制体GUID B预制体GUID]\n",
               stderr);
    return 2;
  }
  int status = 1;
  try {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
      throw std::runtime_error(SDL_GetError());
    }
    const auto* base = SDL_GetBasePath();
    require(base != nullptr, "无法定位程序目录");
    std::string_view utf8{external ? argv[zones ? 2 : argc - 2] : base};
    fs::path path{std::u8string(utf8.begin(), utf8.end())};
    if (!external) {
      path /= "scene";
    }
    status = client(path, entry,
                    stress        ? playback::stress
                    : journey     ? playback::journey
                    : knights     ? playback::knights
                    : knight_test ? playback::knight_test
                    : views       ? playback::views
                    : turnback    ? playback::turnback
                    : route       ? playback::route_test
                    : smoke       ? playback::smoke_test
                                  : playback::interactive,
                    second, smoke && argc == 3 ? argv[2] : nullptr);
    if (journey && status == 0)
      std::puts("JOURNEY_OK");
    if (knight_test && status == 0)
      std::puts("KNIGHT_OK");
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
  }
  SDL_Quit();
  return status;
}
