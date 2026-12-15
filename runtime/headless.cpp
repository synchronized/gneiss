// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/application/application.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>

namespace {
caors::task<std::optional<int>> load_revision(gneiss::shared_scene pending) {
  auto result = co_await pending;
  if (!result->scene)
    co_return std::nullopt;
  co_return std::optional{result->scene->record.revision};
}

bool run(gneiss::application& app, std::string json) {
  auto& project = *app.project();
  auto& a = *project.create_world();
  auto& b = *project.create_world();
  a.set_paused(true);
  auto shared = project.load_scene(std::move(json));
  if (!shared)
    return false;
  auto first = a.spawn(load_revision(*shared));
  auto second = b.spawn(load_revision(*shared));
  if (!first || !second)
    return false;
  // 同一场景分别交付两个 World，第一轮注册等待后关闭 A。
  if (!app.tick(std::chrono::milliseconds{17}))
    return false;
  a.request_stop();
  while (!first->ready() || !second->ready())
    app.poll();
  auto revision = std::move(*second).try_get();
  if (!revision || !*revision || !first->cancelled() || !a.stopped())
    return false;
  std::cout << "World B 接收场景版本 " << **revision << '\n';
  return true;
}
} // namespace

int main(int argc, char** argv) {
  if (argc > 2)
    return 2;
  std::string json = R"({"revision":1})";
  if (argc == 2) {
    std::ifstream input(argv[1], std::ios::binary);
    if (!input) {
      std::cerr << "无法打开场景文件\n";
      return 2;
    }
    json.assign(std::istreambuf_iterator<char>{input}, {});
    if (input.bad())
      return 2;
  }
  gneiss::application app;
  if (app.start() != gneiss::start_result::ready)
    return 1;
  bool ok = run(app, std::move(json));
  app.request_stop();
  while (app.phase() != gneiss::application_phase::stopped)
    app.poll();
  if (!ok)
    std::cerr << "场景读取或任务交付失败\n";
  return ok ? 0 : 1;
}
