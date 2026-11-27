// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "../../support/engine_registry.hpp"
#include "../../support/value_result.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/tasks/scheduler.hpp>
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/asset/asset_manager.hpp>
#include <gneiss/engine/function/input/service.hpp>
#include <gneiss/engine/function/meta_registration.hpp>
#include <gneiss/engine/function/scene/component_registration.hpp>
#include <gneiss/engine/function/scene/components.hpp>
#include <gneiss/engine/function/scene/instantiation.hpp>
#include <gneiss/engine/resource/environment.hpp>
#include <gneiss/engine/resource/input/action_map.hpp>
#include <gneiss/engine/resource/scene.hpp>
#ifdef GNEISS_TEST_NATIVE_WINDOW
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <stdexcept>
#include <string_view>
#include <thread>
namespace {
void check(bool value, const char* message) {
  if (!value)
    throw std::runtime_error(message);
}
#ifdef GNEISS_TEST_NATIVE_WINDOW
void close_pending_window(const char* assets) {
  using namespace gneiss;
  using namespace std::chrono_literals;
  gneiss::tasks::scheduler scheduler({.workers = 1});
  app::configuration config;
  config.asset_root = assets;
  config.executor = &scheduler;
  config.enable_window = true;
  config.window.visible = false;
  config.window.title = "Gneiss Asset pending close test";
  unsigned updates = 0;
  std::shared_ptr<app::application> app;
  check(gneiss::test_support::assign_value(
            app::application::create(config, gneiss::test_support::make_engine_registry()), app) ==
            gneiss::error::success,
        "window create");

  // 窗口关闭策略由宿主 system 决定，使用与 Runtime 相同的实际事件入口。
  app->add_system(gneiss::app::stage::events, "test.close",
                  [&](const gneiss::app::event_context& events) {
                    if (events.close_requested())
                      app->request_exit();
                  });
  app->add_system(gneiss::app::stage::update, "test.update", [&](const auto&) {
    ++updates;
    return gneiss::error::success;
  });
  check(app->step().ok(), "start services");
  const auto updates_before_close = updates;
  std::promise<void> release, entered;
  auto future = release.get_future().share();
  auto started = entered.get_future();
  const auto scope = scheduler.make_scope();
  // 异常时也先放行工作线程，再销毁 Application，避免测试自身制造关闭死锁。
  struct unblock {
    std::promise<void>& release;
    ~unblock() { release.set_value(); }
  };
  {
    unblock guard{release};
    gneiss::tasks::handle handle;
    check(scheduler.submit(
              {.name = "test-input-gate", .scope = scope},
              [future, &entered](const auto&) {
                entered.set_value();
                future.wait();
                return gneiss::tasks::outcome{};
              },
              handle) == gneiss::tasks::submit_result::success,
          "gate submit");
    check(started.wait_for(5s) == std::future_status::ready, "gate started");
    auto request = app->assets().reload<input::action_map>("asset://input/default.input-map.json");
    check(request.ok(), "pending window input");
    check(request->status() == gneiss::error::not_ready, "input remains pending");
    auto environment =
        app->assets().load<gneiss::environment>("asset://input/default.input-map.json");
    check(environment && environment->status() == error::not_ready, "environment remains pending");
    environment->cancel();
    check(!*environment, "host cancels environment before close");
    const auto window = FindWindowW(nullptr, L"Gneiss Asset pending close test");
    check(window != nullptr && PostMessageW(window, WM_CLOSE, 0, 0), "post native close");
    check(app->step().ok() && updates == updates_before_close, "close handled before game update");
    check(!app->accepts_requests(), "close rejects new input requests");
  }
  app->request_exit();
  check(app->run().ok(), "close drains input");
  check(scheduler.close_scope(scope), "close test scope");
  const auto stats = scheduler.stats();
  check(stats.waiting == 0 && stats.running == 0 && stats.retained == 0, "no remaining tasks");
}
#endif
#if GNEISS_TEST_TASK_THREADS || defined(__EMSCRIPTEN__)
// 同一资产在不同宿主登记不同字段，场景引用要求收集后再次绑定。
struct project_asset final : gneiss::asset_object {
  static constexpr auto type_name = "test.project_asset";
  static constexpr auto type_guid = gneiss::guid::from_bytes({0xb1, 0x33});
  project_asset() : asset_object(gneiss::runtime_type_of<project_asset>()) {}
  project_asset(project_asset&& other) noexcept : project_asset() {
    number = other.number;
    scene = std::move(other.scene);
  }
  int number{};
  gneiss::ref<const gneiss::scene> scene;
};
template <bool First>
gneiss::error register_project_asset(gneiss::meta::registry_builder& builder) {
  return gneiss::meta::registration::type<project_asset>(builder)
      .property<&project_asset::number>(gneiss::property_id{1}, First ? "left" : "right")
      .property<&project_asset::scene>(gneiss::property_id{2}, "scene")
      .commit();
}

void check_application_registries(const gneiss::app::configuration& config,
                                  gneiss::tasks::scheduler& scheduler,
                                  const std::filesystem::path& root) {
  using namespace gneiss;
  const auto was_frozen = meta::is_frozen();
  check(create_native({}).failed() && create_native(meta::create_registry()).failed(),
        "world requires a published registry");
  check(app::application::create(config, {}).failed() &&
            app::application::create(config, meta::create_registry()).failed(),
        "reject unpublished registry");
  std::ofstream(root / "project.json")
      << R"({"left":11,"right":29,"scene":{"$asset":"asset://host.scene.json"}})";
  std::array<std::shared_ptr<app::application>, 2> apps;
  std::array<asset_request<project_asset>, 2> requests;
  std::array<asset_request<scene>, 2> scenes;
  for (std::size_t i = 0; i < apps.size(); ++i) {
    auto registry = create_engine_registry(i == 0 ? register_project_asset<true>
                                                  : register_project_asset<false>);
    check(registry.ok(), "publish host registry");
    if (i == 0) {
      const serialization::write_context context{*registry};
      scene_description source;
      source.uuid = guid::generate();
      auto& instance = source.objects.emplace_back();
      instance.uuid = guid::generate();
      instance.prefab.emplace().uri = "asset://host.prefab.json";
      prefab_description prefab;
      prefab.uuid = guid::generate();
      prefab.root_uuid = guid::generate();
      auto& node = prefab.objects.emplace_back();
      node.uuid = prefab.root_uuid;
      node.components.set(camera_description{{1.0F, 0.1F, 100.0F}});
      instance.prefab->overrides.push_back(
          {.key = {.target = {node.uuid, camera_description::type_guid,
                              node.components.get<camera_description>()->uuid},
                   .path = {property_id{1}, property_id{2}}},
           .operation = value{0.25F}});
      auto scene_file = asset_file::serialize(context, source);
      auto prefab_file = asset_file::serialize(context, prefab);
      check(scene_file && prefab_file, "serialize scene fixtures");
      std::ofstream(root / "host.scene.json") << *scene_file;
      std::ofstream(root / "host.prefab.json") << *prefab_file;
    }
    auto created = app::application::create(config, *registry);
    check(created.ok(), "create isolated application");
    apps[i] = std::move(*created);
  }
  // 调用者句柄已释放；两个应用各自在首次 step 启动服务。
  for (std::size_t i = 0; i < apps.size(); ++i) {
    check(apps[i]->step().ok(), "start isolated application");
    auto request = apps[i]->assets().load<project_asset>("asset://project.json");
    check(request.ok(), "select host decoder");
    requests[i] = std::move(*request);
    auto scene_request = apps[i]->assets().load<scene>("asset://host.scene.json");
    check(scene_request.ok(), "load scene with prefab");
    scenes[i] = std::move(*scene_request);
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (requests[0].status() == error::not_ready || requests[1].status() == error::not_ready ||
         scenes[0].status() == error::not_ready || scenes[1].status() == error::not_ready) {
    if (scheduler.mode() == tasks::execution_mode::cooperative)
      check(scheduler.run_ready().status == tasks::drive_status::success,
            "drive isolated requests");
    for (const auto& app : apps)
      check(app->step().ok(), "advance isolated requests");
    check(std::chrono::steady_clock::now() < deadline, "isolated requests timeout");
    std::this_thread::yield();
  }
  for (std::size_t i = 0; i < apps.size(); ++i) {
    auto result = requests[i].take();
    check(result && (*result)->number == (i == 0 ? 11 : 29) && (*result)->scene &&
              (*result)->scene->source().uri == "asset://host.scene.json",
          "host field and reference");
    auto loaded = scenes[i].take();
    check(loaded && *loaded == (*result)->scene && (*loaded)->content(), "scene identity");
    auto& prefabs = (*loaded)->content()->prefabs;
    auto dependency = prefabs.find("asset://host.prefab.json");
    check(dependency != prefabs.end() && dependency->second.description &&
              dependency->second.description->objects.size() == 1 &&
              dependency->second.description->objects[0].components.get<camera_description>(),
          "nested prefab retains registered component");
    auto owner = create_native(apps[i]->registry());
    check(owner && (*owner)->registry() == apps[i]->registry(), "world retains host registry");
    auto& world = **owner;
    const auto& content = *(*loaded)->content();
    auto composed = compose_scene(world.registry(), *content.description,
                                  {{dependency->first, dependency->second.description.get()}});
    check(composed && composed->conflicts.empty(), "replay host prefab overrides");
    meta::registry_builder empty_builder;
    auto empty = empty_builder.freeze();
    check(empty.ok(), "publish empty host registry");
    auto missing = compose_scene(*empty, *content.description,
                                 {{dependency->first, dependency->second.description.get()}});
    check(missing && missing->conflicts.size() == 1 &&
              missing->conflicts.begin()->second.front().diagnostic.error == error::not_found,
          "registry missing the camera field reports an override conflict");
    auto instance = world.create_scene();
    check(instance.ok(), "create isolated runtime scene");
    auto built = instantiate(*instance, *composed, {});
    check(built && built->objects.size() == 1, "instantiate host scene");
    const auto entity = built->objects.front().entity;
    auto camera = world.find(entity).try_component<camera_component>();
    check(camera && camera->settings.near_plane == 0.25F &&
              dependency->second.description->objects[0]
                      .components.get<camera_description>()
                      ->settings.near_plane == 0.1F,
          "override changes instance and preserves prefab source");
    const auto position = value{math::vector3{2, 3, 4}};
    check(write_component_property(world, entity.get(), math::transform::type_guid, property_id{1},
                                   position)
              .ok(),
          "write host transform");
    auto read =
        read_component_property(world, entity.get(), math::transform::type_guid, property_id{1});
    check(read && *read == position, "read host transform");
    auto primary =
        read_component_property(world, entity.get(), camera_description::type_guid, property_id{4});
    check(primary && write_component_property(world, entity.get(), camera_description::type_guid,
                                              property_id{4}, *primary) == error::unsupported,
          "inspect host camera and enforce field policy");
    instance->unload();
    apps[i]->request_exit();
    check(apps[i]->run().ok(), "close isolated application");
  }
  check(meta::is_frozen() == was_frozen, "explicit application leaves default registry alone");
}
#endif
void run(const char* assets, bool cooperative) {
  using namespace gneiss;
  using namespace std::chrono_literals;
  gneiss::tasks::scheduler scheduler({.workers = 1,
                                      .mode = cooperative
                                                  ? gneiss::tasks::execution_mode::cooperative
                                                  : gneiss::tasks::execution_mode::thread_pool});
  const auto root = std::filesystem::temp_directory_path() /
                    ("gneiss-asset-application-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(root / "input");
  const auto file = root / "input/default.input-map.json";
  std::filesystem::copy_file(std::filesystem::path(assets) / "input/default.input-map.json", file);
  struct cleanup {
    std::filesystem::path path;
    ~cleanup() {
      std::error_code error;
      std::filesystem::remove_all(path, error);
    }
  } guard{root};
  const auto root_text = root.generic_string();
  app::configuration config;
  config.asset_root = root_text;
  config.executor = &scheduler;
#if GNEISS_TEST_TASK_THREADS || defined(__EMSCRIPTEN__)
  check_application_registries(config, scheduler, root);
#endif
  std::shared_ptr<app::application> app;
  unsigned frames = 0;
  check(gneiss::test_support::assign_value(
            app::application::create(config, gneiss::test_support::make_engine_registry()), app) ==
            gneiss::error::success,
        "create");

  app->add_system(gneiss::app::stage::update, "test.update", [&](const auto&) {
    ++frames;
    return gneiss::error::success;
  });
  check(app->step().ok(), "start services");
#if !GNEISS_TEST_TASK_THREADS && !defined(__EMSCRIPTEN__)
  // 未配置真实异步后端的平台不能恢复旧同步回退；浏览器内存后端则验证完整加载流程。
  auto unsupported =
      app->assets().reload<input::action_map>("asset://input/default.input-map.json");
  check(unsupported.ok(), "unsupported backend request");
  for (unsigned i = 0; i < 8 && unsupported->status() == gneiss::error::not_ready; ++i)
    check(app->step().ok(), "unsupported backend completion");
  check(unsupported->status() == gneiss::error::unsupported, "no synchronous async fallback");
  app->request_exit();
  check(app->run().ok(), "unsupported backend shutdown");
  return;
#endif
  const auto wait = [&](const auto& request) {
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    do {
      if (cooperative)
        check(scheduler.run_ready().status == gneiss::tasks::drive_status::success, "drive");
      check(app->step().ok(), "run");
      check(std::chrono::steady_clock::now() < deadline, "timeout");
#if GNEISS_TEST_TASK_THREADS
      std::this_thread::sleep_for(1ms);
#endif
    } while (request.status() == gneiss::error::not_ready);
  };
  const auto close = [&] {
    app->request_exit();
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    for (;;) {
      if (cooperative)
        check(scheduler.run_ready().status == gneiss::tasks::drive_status::success, "close drive");
      const auto status = app->step();
      check(status.ok(), "staged shutdown progress");
      if (*status == gneiss::app::lifecycle::stopped)
        break;
      check(std::chrono::steady_clock::now() < deadline, "close timeout");
#if GNEISS_TEST_TASK_THREADS
      std::this_thread::sleep_for(1ms);
#endif
    }
  };
  const auto environment_file = root / "environment.bin";
  std::ofstream(environment_file, std::ios::binary) << "first";
  auto environment_request = app->assets().load<gneiss::environment>("asset://environment.bin");
  check(environment_request.ok(), "environment request");
  wait(*environment_request);
  auto environment = environment_request->take();
  check(environment.ok(), "environment loaded");
  auto snapshot = (*environment)->snapshot();
  check(snapshot && snapshot->size() == 5, "environment immutable bytes");
  std::ofstream(environment_file, std::ios::binary) << "second";
  auto reloaded = app->assets().reload<gneiss::environment>("asset://environment.bin");
  check(reloaded.ok(), "environment reload");
  wait(*reloaded);
  auto replacement = reloaded->take();
  check(replacement && *replacement == *environment && snapshot->size() == 5 &&
            (*environment)->snapshot()->size() == 6,
        "environment identity and old snapshot");
  std::ofstream(environment_file, std::ios::binary).close();
  auto empty_environment = app->assets().reload<gneiss::environment>("asset://environment.bin");
  check(empty_environment.ok(), "empty environment admitted");
  wait(*empty_environment);
  check(empty_environment->status() == error::invalid_argument &&
            (*environment)->snapshot()->size() == 6,
        "invalid environment preserves content");
  std::filesystem::resize_file(environment_file, 64U * 1024U * 1024U + 1U);
  auto oversized_environment = app->assets().reload<gneiss::environment>("asset://environment.bin");
  check(oversized_environment.ok(), "oversized environment admitted");
  wait(*oversized_environment);
  check(oversized_environment->status().failed() && (*environment)->snapshot()->size() == 6,
        "environment source limit");

  auto request = app->assets().reload<input::action_map>("asset://input/default.input-map.json");
  check(request.ok(), "begin");
  wait(*request);
  auto loaded = request->take();
  check(loaded.ok() && frames > 0, "loaded while application advances");
  input::action_id absent;
  check(app->input().find_action("move_horizontal", absent) != error::success,
        "loading does not implicitly apply input");
  check(app->input().replace_action_map(*(*loaded)->snapshot()).ok(), "host applies input");
  {
    std::ofstream oversized(root / "input/oversized.json", std::ios::binary);
    oversized << std::string(gneiss::input::maximum_action_map_bytes + 1, ' ');
  }
  auto oversized = app->assets().reload<input::action_map>("asset://input/oversized.json");
  check(oversized.ok(), "async oversized request admitted");
  wait(*oversized);
  check(oversized->status() == error::invalid_argument, "async document limit");
  gneiss::input::action_id original;
  check(app->input().find_action("move_horizontal", original) == gneiss::error::success,
        "original action");
  {
    std::ofstream invalid(file);
    invalid << "{}";
  }
  auto invalid = app->assets().reload<input::action_map>("asset://input/default.input-map.json");
  check(invalid.ok(), "reload");
  wait(*invalid);
  check(!invalid->take(), "invalid reload failed");
  gneiss::input::action_id retained;
  check(app->input().find_action("move_horizontal", retained) == gneiss::error::success &&
            retained == original,
        "failure preserves action identity");
  auto cancelled = app->assets().reload<input::action_map>("asset://input/missing.json");
  check(cancelled.ok(), "cancel begin");
  cancelled->cancel();
  check(!*cancelled, "host releases request");
  std::filesystem::copy_file(std::filesystem::path(assets) / "input/default.input-map.json", file,
                             std::filesystem::copy_options::overwrite_existing);
  auto pending = app->assets().reload<input::action_map>("asset://input/default.input-map.json");
  check(pending.ok(), "shutdown begin");
  close();
  check(!app->accepts_requests(), "shutdown rejects requests");
  // 资产管理器关闭只排空自身 scope，不能关闭借用的宿主调度器。
  app.reset();
  check(gneiss::test_support::assign_value(
            app::application::create(config, gneiss::test_support::make_engine_registry()), app) ==
            gneiss::error::success,
        "recreate application");

  check(app->step().ok(), "restart services");
  auto reopened = app->assets().reload<input::action_map>("asset://input/default.input-map.json");
  check(reopened.ok(), "new owner begins input");
  wait(*reopened);
  auto reopened_map = reopened->take();
  check(reopened_map.ok(), "new owner independently loads input");
  check(app->input().replace_action_map(*(*reopened_map)->snapshot()).ok(),
        "new owner applies input");
  close();
}
}
int main(int argc, char** argv) {
  try {
#ifdef GNEISS_TEST_NATIVE_WINDOW
    if (argc == 3 && std::string_view{argv[2]} == "--native-window") {
      close_pending_window(argv[1]);
      return 0;
    }
#endif
    if (argc != 2)
      return 2;
    const auto* root = argv[1];
#if GNEISS_TEST_TASK_THREADS
    run(root, false);
#endif
    run(root, true);
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
  }
}
