// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/execution/manual_executor.h>
#include <cstdlib>
#include <fstream>
#include <gneiss/infrastructure/io/native.h>
#include <iostream>
#include <latch>
#include <source_location>
#include <thread>
#include <uv.h>
#include <vector>

namespace {
using namespace gneiss;
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok) {
    std::cerr << "文件故障检查失败 " << at.line() << std::endl;
    std::abort();
  }
}
// 单循环夹具。每次仅打开一个真实文件，向被测后端重复交付相同数字。
constexpr uv_file alias_fd = 91;
uv_file real_fd = -1;
uv_fs_cb on_open{}, on_close{};
enum class fault { none, stat, read, close_submit, close_callback, hold };
std::atomic<fault> inject{};
std::atomic_int closes{};
std::latch started(1), resume_io(1);
std::vector<int64_t> order;
int reject(uv_fs_t* req) {
  auto data = req->data;
  *req = {};
  req->data = data;
  return UV_EIO;
}
}
extern "C" int probe_open(uv_loop_t* loop, uv_fs_t* req, const char* path, int flags, int mode,
                          uv_fs_cb cb) {
  check(real_fd == -1);
  on_open = cb;
  return uv_fs_open(loop, req, path, flags, mode, [](uv_fs_t* op) {
    if (op->result >= 0) {
      real_fd = static_cast<uv_file>(op->result);
      op->result = alias_fd;
    }
    on_open(op);
  });
}
extern "C" int probe_stat(uv_loop_t* loop, uv_fs_t* req, uv_file fd, uv_fs_cb cb) {
  check(fd == alias_fd);
  if (inject == fault::stat)
    return reject(req);
  return uv_fs_fstat(loop, req, real_fd, cb);
}
extern "C" int probe_read(uv_loop_t* loop, uv_fs_t* req, uv_file fd, const uv_buf_t bufs[],
                          unsigned n, int64_t offset, uv_fs_cb cb) {
  check(fd == alias_fd && real_fd >= 0);
  if (inject == fault::read)
    return reject(req);
  if (inject == fault::hold) {
    started.count_down();
    resume_io.wait();
  }
  order.push_back(offset);
  return uv_fs_read(loop, req, real_fd, bufs, n, offset, cb);
}
extern "C" int probe_close(uv_loop_t* loop, uv_fs_t* req, uv_file fd, uv_fs_cb cb) {
  check(fd == alias_fd && real_fd >= 0);
  if (cb && inject == fault::close_submit)
    return reject(req);
  if (!cb) {
    auto result = uv_fs_close(loop, req, real_fd, nullptr);
    real_fd = -1;
    ++closes;
    return result;
  }
  on_close = cb;
  return uv_fs_close(loop, req, real_fd, [](uv_fs_t* op) {
    check(op->result == 0);
    real_fd = -1;
    if (inject == fault::close_callback)
      op->result = UV_EIO;
    on_close(op);
    ++closes;
  });
}
int main() {
  std::ofstream("fault-a", std::ios::binary) << "abcdefghijklmnop";
  std::ofstream("fault-b", std::ios::binary) << "XY";
  io::runtime storage;
  io::native_loop loop(storage);
  auto open = loop.open_file();
  caors::async_runtime host;
  caors::manual_executor game{128};
  auto spawn = [&](auto task) {
    auto job = host.root_scope().spawn(std::move(task), caors::executor_ref{game});
    check(bool(job));
    return std::move(*job);
  };
  auto run = [&](auto task) {
    auto job = spawn(std::move(task));
    while (!job.ready())
      game.poll();
    return std::move(job).get();
  };
  check(run(open("fault-missing", 16)).error() == io::error::not_found);
  inject = fault::stat;
  check(run(open("fault-a", 16)).error() == io::error::failed);
  while (closes < 1)
    std::this_thread::yield();
  inject = fault::none;
  auto file = run(open("fault-a", 16));
  check(bool(file));
  inject = fault::read;
  check(run(file->read_all_async(16)).error() == io::error::failed);
  inject = fault::hold;
  auto first = spawn(file->read_at_async(0, 1));
  for (int i = 0; i < 8; ++i)
    game.poll();
  started.wait();
  std::vector<caors::join_handle<io::result<io::bytes>>> jobs;
  for (unsigned i = 1; i <= 11; ++i)
    jobs.push_back(
        spawn(file->read_at_async(i, 1, i == 1 ? io::priority::background : io::priority::urgent)));
  for (int i = 0; i < 8; ++i)
    game.poll();
  inject = fault::close_submit;
  file->reset();
  (void)first.request_cancel();
  check(closes == 1);
  resume_io.count_down();
  for (unsigned i = 0; i < jobs.size(); ++i) {
    while (!jobs[i].ready())
      game.poll();
    auto bytes = std::move(jobs[i]).get();
    check(bytes && bytes->view()[0] == static_cast<std::byte>('b' + i));
  }
  while (!first.ready() || !host.drained() || closes < 2) {
    game.poll();
    std::this_thread::yield();
  }
  check(!loop.close_failed());
  auto cancelled = std::move(first).try_get();
  check(!cancelled || (!*cancelled && cancelled->error() == io::error::cancelled));
  check(order == std::vector<int64_t>{0, 2, 3, 4, 5, 6, 7, 8, 9, 1, 10, 11});
  inject = fault::none;
  auto next = run(open("fault-b", 16));
  check(next && run(next->read_at_async(1, 1))->view()[0] == std::byte{'Y'});
  inject = fault::close_callback;
  loop.close();
  while (!loop.stopped())
    std::this_thread::yield();
  check(loop.close_failed() && closes == 3);
  check(run(next->read_at_async(0, 1)).error() == io::error::closed);
  game.close();
}
