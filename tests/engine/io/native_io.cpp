// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <barrier>
#include <caors/platform/detection.h>
#include <cstdlib>
#include <fstream>
#include <gneiss/application/application.h>
#include <iostream>
#include <source_location>
#include <thread>
#include <uv.h>
#if !CAORS_PLATFORM_WINDOWS
#include <sys/stat.h>
#endif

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
  check(!app.directory(".", 10));
  check(!app.directory(
      std::filesystem::path{root.native() + std::filesystem::path::string_type(1, 0)}, 10));
  auto upper = open("res://EXACT");
  if (std::filesystem::exists(root / "EXACT"))
    check(upper && upper->size() == 131072);
  else
    check(!upper && upper.error() == io::error::not_found);
  if (upper)
    upper->reset();
  check(open("res://absent.json").error() == io::error::not_found);
  check(open("res://too-large").error() == io::error::limit);
  auto f = open("res://exact");
  check(f && f->size() == 131072);
  check(f->capabilities().random_access && f->capabilities().known_size);
  check(app.storage().state()->budget.used() == 0);
  {
    auto start = world.spawn(f->read_at_async(0, 1));
    auto across = world.spawn(f->read_at_async(65535, 65537));
    check(start && across);
    while (!start->ready() || !across->ready())
      app.poll();
    auto first = std::move(*start).get();
    auto range = std::move(*across).get();
    check(first && first->view()[0] == std::byte{'a'});
    check(range && range->view().size() == 65537 && range->view()[0] == std::byte{'b'} &&
          range->view()[65536] == std::byte{'z'});
  }
  {
    std::vector<io::file_handle> held;
    for (int i = 0; i < 63; ++i) {
      auto another = open("res://exact");
      check(bool(another));
      held.push_back(std::move(*another));
    }
    check(open("res://exact").error() == io::error::busy);
    held.back().reset();
    auto replacement = open("res://input.json");
    check(replacement && replacement->size() != 131072);
  }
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
template <class T> T run(caors::task<T> task) {
  caors::manual_executor executor{8};
  caors::async_runtime host;
  auto job = host.root_scope().spawn(std::move(task), caors::executor_ref{executor});
  check(bool(job));
  while (!job->ready() || !host.drained()) {
    executor.poll();
    std::this_thread::yield();
  }
  executor.close();
  return std::move(*job).get();
}
void concurrent_reads(const std::filesystem::path& root) {
  io::file_handle file;
  vfs::mount_source directory;
  {
    io::runtime rt;
    io::native_loop loop(rt);
    directory = vfs::directory(loop, root, 131072);
    vfs::mounts mounts;
    auto id = mounts.mount("res://", 0, directory);
    check(bool(id));
    auto opened = run(mounts.open("res://exact"));
    check(bool(opened));
    file = *opened;
    auto index = run(mounts.open("res://index"));
    check(bool(index));
    auto package = run(vfs::package_async(file, *index));
    check(package && mounts.mount("pack://", 1, *package));
    auto item = run(mounts.open("pack://tail"));
    check(item && run(item->read_all_async(1))->view()[0] == std::byte{'z'});
    std::barrier gate(9);
    std::vector<std::jthread> readers;
    for (int i = 0; i < 8; ++i) {
      readers.emplace_back([&, i] {
        auto task = mounts.open("res://exact");
        gate.arrive_and_wait();
        auto another = run(std::move(task));
        check(bool(another));
        for (int j = 0; j < 8; ++j) {
          auto offset = (i + j) % 2 ? 65535u : 0u;
          auto read = run(file.read_at_async(offset, 1));
          check(read && read->view()[0] == (offset ? std::byte{'b'} : std::byte{'a'}));
        }
      });
    }
    gate.arrive_and_wait();
    check(bool(mounts.unmount(*id)));
    readers.clear();
    mounts.close();
    check(run(file.read_at_async(0, 1))->view()[0] == std::byte{'a'});
    // 截断已经打开的文件，确认严格读取不交付前半段。
    auto short_file = run(directory->open("shrink"));
    check(short_file && short_file->size() == 5);
    std::filesystem::resize_file(root / "shrink", 2);
    check(run(short_file->read_all_async(5)).error() == io::error::truncated);
    loop.close();
    while (!loop.stopped())
      std::this_thread::yield();
    check(run(file.read_at_async(0, 1)).error() == io::error::closed);
  }
  check(run(file.read_at_async(0, 1)).error() == io::error::closed);
  check(run(directory->open("exact")).error() == io::error::closed);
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
  std::string content(131072, 'z');
  content[0] = 'a';
  content[65535] = 'b';
  std::ofstream(root / "exact", std::ios::binary) << content;
  std::ofstream(root / "too-large", std::ios::binary) << std::string(131073, 'y');
  std::ofstream(root / "index", std::ios::binary) << "GNEISS-VFS-1\n131071\t1\ttail\n";
  std::ofstream(root / "shrink", std::ios::binary) << "abcde";
  {
    // 可信目录允许链接指向挂载根外，目标仍位于测试工作目录内。
    auto outside = std::filesystem::current_path() / "native-link-target";
    std::filesystem::create_directories(outside);
    std::ofstream(outside / "item", std::ios::binary) << "linked";
    auto link = root / "trusted-directory";
    if (!std::filesystem::exists(link)) {
      std::error_code ec;
      std::filesystem::create_directory_symlink(outside, link, ec);
#if CAORS_PLATFORM_WINDOWS
      // 没有创建符号链接权限的 Windows 主机仍可验证目录联接。
      if (ec) {
        auto a = outside.u8string(), b = link.u8string();
        uv_fs_t request{};
        auto rc =
            uv_fs_symlink(nullptr, &request, std::string(a.begin(), a.end()).c_str(),
                          std::string(b.begin(), b.end()).c_str(), UV_FS_SYMLINK_JUNCTION, nullptr);
        uv_fs_req_cleanup(&request);
        check(rc == 0);
      }
#else
      check(!ec);
#endif
    }
    check(std::filesystem::equivalent(link, outside));
    io::runtime storage;
    io::native_loop loop(storage);
    auto provider = vfs::directory(loop, root, 131072);
    auto linked = run(provider->open("trusted-directory/item"));
    check(linked && linked->size() == 6);
    check(run(provider->open("../native-link-target/item")).error() == io::error::invalid);
#if !CAORS_PLATFORM_WINDOWS
    auto pipe = root / "pipe";
    if (!std::filesystem::exists(pipe))
      check(mkfifo(pipe.c_str(), 0600) == 0);
    check(run(provider->open("pipe")).error() == io::error::unsupported);
#endif
  }
  check_directory(root);
  concurrent_reads(root);
  stop_pending(root);
}
