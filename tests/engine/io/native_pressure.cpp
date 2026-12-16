// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/execution/manual_executor.h>
#include <cstdlib>
#include <fstream>
#include <gneiss/infrastructure/io/native.h>
#include <latch>
#include <thread>
#include <uv.h>
#include <vector>

namespace {
using namespace gneiss;
void check(bool ok) {
  if (!ok)
    std::abort();
}
// 仅此测试进程使用单线程 libuv 池。阻塞工作线程，循环和 Caors 执行器仍可推进。
struct stalled_pool {
  uv_loop_t loop{};
  uv_work_t work{};
  std::latch started{1}, release{1};
  stalled_pool() {
    check(uv_loop_init(&loop) == 0);
    work.data = this;
    check(uv_queue_work(
              &loop, &work,
              [](uv_work_t* op) {
                auto& pool = *static_cast<stalled_pool*>(op->data);
                pool.started.count_down();
                pool.release.wait();
              },
              [](uv_work_t*, int status) { check(status == 0); }) == 0);
    started.wait();
  }
  ~stalled_pool() {
    release.count_down();
    uv_run(&loop, UV_RUN_DEFAULT);
    check(uv_loop_close(&loop) == 0);
  }
};
}
int main() {
  using namespace gneiss;
  std::ofstream("pressure.bin", std::ios::binary) << "data";
  io::runtime storage;
  io::native_loop loop(storage);
  caors::async_runtime host;
  caors::manual_executor game{256};
  auto spawn = [&](auto task) {
    auto j = host.root_scope().spawn(std::move(task), caors::executor_ref{game});
    check(bool(j));
    return std::move(*j);
  };
  auto opened = spawn(loop.open_file()("pressure.bin", 4));
  while (!opened.ready())
    game.poll();
  auto file = std::move(opened).get();
  check(bool(file));
  std::vector<caors::join_handle<io::result<io::bytes>>> jobs;
  {
    stalled_pool blocked;
    for (int i = 0; i < 48; ++i)
      jobs.push_back(spawn(file->read_at_async(0, 4)));
    file->reset();
    for (int i = 0; i < 12; ++i)
      game.poll();
    int rejected = 0;
    for (auto& job : jobs) {
      if (!job.ready())
        continue;
      auto r = std::move(job).get();
      check(!r && r.error() == io::error::busy);
      ++rejected;
    }
    check(rejected >= 12 && rejected <= 16);
    storage.close();
    loop.close();
    host.close();
    host.request_cancel();
    game.poll();
    check(!loop.stopped());
  }
  while (!host.drained() || !loop.stopped()) {
    game.poll();
    std::this_thread::yield();
  }
  check(storage.state()->budget.used() == 0);
  game.close();
}
