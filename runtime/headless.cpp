// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/application/application.h>

#include <caors/execution/thread_pool.h>
#include <caors/platform/detection.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace {
constexpr std::size_t max_scene_bytes = 16u << 20;
// 无窗口示例每个进程仅登记一个输入，示例身份不写入原始文件。
constexpr gneiss::asset::ref<gneiss::scene_record> input_scene{
    caors::guid::literal("bb9f9f0d-8afd-43e9-96f4-ecfe64f5519c")};
int run(gneiss::application& app, const char* filename) {
  using namespace gneiss;
  auto& project = *app.project();
  std::string path = "res://scene.json";
  vfs::mount_source provider;
#if GNEISS_HAS_NATIVE_IO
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
      // Web 的栈还需容纳解码调用链，读取缓冲只在有文件输入时分配。
      constexpr std::size_t chunk_size = 65536;
      auto chunk = std::make_unique_for_overwrite<char[]>(chunk_size);
      while (file) {
        file.read(chunk.get(), chunk_size);
        auto n = static_cast<std::size_t>(file.gcount());
        if (n > max_scene_bytes - input.size() ||
            !io::reserve_for_append(input, n, max_scene_bytes))
          return 2;
        input.append(std::as_bytes(std::span{chunk.get(), n}));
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
  auto& manager = project.assets();
  auto type = project.reflection()->registry.resolve<scene_record>().stable_id();
  if (!manager.set_source(input_scene.id(), {type, 1, path, max_scene_bytes}))
    return 2;
  auto first = a.spawn(manager.load_async(input_scene));
  auto second = b.spawn(manager.load_async(input_scene));
  if (!first || !second)
    return 1;
  if (!app.tick(std::chrono::milliseconds{17}))
    return 1;
  a.request_stop();
  while (!first->ready() || !second->ready()) {
    app.poll();
    std::this_thread::yield();
  }
  auto outcome = std::move(*second).try_get();
  if (!outcome)
    return 1;
  if (!*outcome)
    return outcome->error() == asset::error::read ? 2 : 1;
  if (!a.stopped())
    return 1;
  if (!first->cancelled()) {
    auto stopped = std::move(*first).try_get();
    if (!stopped || *stopped || stopped->error() != asset::error::cancelled)
      return 1;
  }
  std::cout << "World B 接收场景版本 " << (**outcome)->revision << '\n';
  return 0;
}
} // namespace

int main(int argc, char** argv) {
  if (argc > 2)
    return 2;
  gneiss::application_options options;
  if (caors::thread_pool::supported() && !CAORS_PLATFORM_WEB)
    options.background_threads = 2;
  gneiss::application app{options};
  if (app.start() != gneiss::start_result::ready)
    return 1;
  int status = run(app, argc == 2 ? argv[1] : nullptr);
  app.request_stop();
  while (app.phase() != gneiss::application_phase::stopped) {
    app.poll();
    std::this_thread::yield();
  }
#if GNEISS_HAS_NATIVE_IO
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
