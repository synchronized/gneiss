// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/application/application.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <source_location>
#include <thread>

namespace {
using namespace gneiss;
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok) {
    std::cerr << "原生文件检查失败 " << at.line() << std::endl;
    std::abort();
  }
}
void check_directory(const std::filesystem::path& root) {
  application app;
  check(app.start() == start_result::ready);
  auto& project = *app.project();
  auto& files = project.files();
  auto& world = *project.create_world();
  auto provider = app.directory(root, 131072);
  check(provider && files.mount("res://", 0, provider));
  auto open = [&](std::string_view name) {
    auto job = world.spawn(files.open(name));
    check(bool(job));
    while (!job->ready()) {
      app.poll();
      std::this_thread::yield();
    }
    return std::move(*job).get();
  };
  for (auto path : {"res://../data", "res://NUL.txt", "res://C:bad", "res://data.", "res://com1"})
    check(!open(path));
  check(open("res://absent.json").error() == io::error::not_found);
  check(open("res://too-large").error() == io::error::limit);
  auto f = open("res://exact");
  check(f && f->size() == 131072);
  auto scene = project.load_scene_file("res://input.json", 512);
  check(bool(scene));
  std::jthread remove([&] { check(bool(files.unmount("res://", 0))); });
  remove.join();
  while (!scene->ready()) {
    app.poll();
    std::this_thread::yield();
  }
  auto loaded = scene->try_get();
  check(loaded && (*loaded)->scene && (*loaded)->scene->record.revision == 53);
  auto old = world.spawn(f->read_at_async(131070, 2));
  check(bool(old));
  while (!old->ready())
    app.poll();
  auto tail = std::move(*old).get();
  check(tail && tail->view()[1] == std::byte{'z'});
  app.request_stop();
  while (app.phase() != application_phase::stopped) {
    app.poll();
    std::this_thread::yield();
  }
}
void stop_pending(const std::filesystem::path& root) {
  application app;
  check(app.start() == start_result::ready);
  auto& project = *app.project();
  check(bool(project.files().mount("res://", 0, app.directory(root, 150000))));
  std::vector<shared_scene> operations;
  for (int i = 0; i < 48; ++i) {
    auto job = project.load_scene_file("res://exact", 150000);
    check(bool(job));
    operations.push_back(*job);
  }
  app.poll();
  app.request_stop();
  app.request_stop();
  while (app.phase() != application_phase::stopped) {
    app.poll();
    std::this_thread::yield();
  }
  for (auto& job : operations)
    check(job.ready());
  check(app.storage().state()->budget.used() == 0);
}
}
int main() {
  auto root = std::filesystem::current_path() / "native-input";
  std::filesystem::create_directories(root);
  std::ofstream(root / "input.json") << R"({"revision":53})";
  std::ofstream(root / "exact", std::ios::binary) << std::string(131072, 'z');
  std::ofstream(root / "too-large", std::ios::binary) << std::string(131073, 'y');
  check_directory(root);
  stop_pending(root);
}
