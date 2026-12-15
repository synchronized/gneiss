// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/application.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <utility>

namespace {
constexpr std::size_t max_scene_bytes = 16u << 20;
caors::task<std::optional<int>> load_revision(gneiss::shared_scene pending) {
  auto result = co_await pending;
  if (!result->scene)
    co_return std::nullopt;
  co_return std::optional{result->scene->record.revision};
}

int run(gneiss::application& app, const char* filename) {
  using namespace gneiss;
  auto& project = *app.project();
  std::string path = "res://scene.json";
  vfs::mount_source provider;
#ifdef GNEISS_NATIVE_IO
  if (filename) {
    std::error_code ec;
    auto absolute = std::filesystem::absolute(filename, ec);
    if (ec)
      return 2;
    provider = app.directory(absolute.parent_path(), max_scene_bytes);
    auto name = absolute.filename().u8string();
    path = "res://" + std::string(name.begin(), name.end());
  } else
#endif
  {
    // 仅依赖 Caors 的入口在宿主加载有界输入，运行时统一从内存挂载读取。
    caors::byte_buffer input(app.storage().state()->budget);
    if (filename) {
      std::ifstream file(filename, std::ios::binary);
      if (!file)
        return 2;
      char chunk[65536];
      while (file) {
        file.read(chunk, sizeof chunk);
        auto n = static_cast<std::size_t>(file.gcount());
        if (n > max_scene_bytes - input.size() ||
            !io::reserve_for_append(input, n, max_scene_bytes))
          return 2;
        input.append(std::as_bytes(std::span{chunk, n}));
      }
      if (file.bad())
        return 2;
    } else {
      constexpr std::string_view sample = R"({"revision":1})";
      input.append(std::as_bytes(std::span{sample}));
    }
    auto data = std::move(input).freeze();
    if (!data)
      return 2;
    auto memory = vfs::memory(app.storage(), {{"scene.json", std::move(*data)}});
    if (!memory)
      return 2;
    provider = std::move(*memory);
  }
  if (!project.files().mount("res://", 0, std::move(provider)))
    return 2;
  auto& a = *project.create_world();
  auto& b = *project.create_world();
  a.set_paused(true);
  auto shared = project.load_scene_file(path, max_scene_bytes);
  if (!shared)
    return 1;
  auto first = a.spawn(load_revision(*shared));
  auto second = b.spawn(load_revision(*shared));
  if (!first || !second)
    return 1;
  if (!app.tick(std::chrono::milliseconds{17}))
    return 1;
  a.request_stop();
  while (!first->ready() || !second->ready()) {
    app.poll();
    std::this_thread::yield();
  }
  auto scene = shared->try_get();
  if (scene && (*scene)->outcome == scene_load::status::read_failed)
    return 2;
  auto revision = std::move(*second).try_get();
  if (!revision || !*revision || !first->cancelled() || !a.stopped())
    return 1;
  std::cout << "World B 接收场景版本 " << **revision << '\n';
  return 0;
}
} // namespace

int main(int argc, char** argv) {
  if (argc > 2)
    return 2;
  gneiss::application app;
  if (app.start() != gneiss::start_result::ready)
    return 1;
  int status = run(app, argc == 2 ? argv[1] : nullptr);
  app.request_stop();
  while (app.phase() != gneiss::application_phase::stopped) {
    app.poll();
    std::this_thread::yield();
  }
#ifdef GNEISS_NATIVE_IO
  if (app.native_close_failed()) {
    std::cerr << "原生文件关闭失败\n";
    return 2;
  }
#endif
  if (status == 1)
    std::cerr << "场景解码或任务交付失败\n";
  if (status == 2)
    std::cerr << "场景路径、文件读取或大小限制错误\n";
  return status;
}
