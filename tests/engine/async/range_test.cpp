// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/function/files/backends/native.hpp>
#include <gneiss/engine/io/read_range.hpp>
#include <gneiss/engine/platform/io/executor.hpp>

#include <stdexcept>
#include <thread>

namespace {
using namespace gneiss;

void check(bool ok) {
  if (!ok)
    throw std::runtime_error("协程读取契约失败");
}

// 测试宿主持有根帧，可以在 IO 已接受、所属线程尚未分发时释放等待者。
struct root {
  struct promise_type {
    root get_return_object() {
      return root{std::coroutine_handle<promise_type>::from_promise(*this)};
    }
    std::suspend_never initial_suspend() noexcept { return {}; }
    std::suspend_always final_suspend() noexcept { return {}; }
    void return_void() noexcept {}
    void unhandled_exception() noexcept { std::terminate(); }
  };
  explicit root(std::coroutine_handle<promise_type> frame) : frame(frame) {}
  root(const root&) = delete;
  ~root() { frame.destroy(); }
  std::coroutine_handle<promise_type> frame;
};

using bytes_read = result<files::bytes>;
root observe(async::task<bytes_read> read, std::optional<bytes_read>& outcome,
             std::thread::id owner, unsigned& calls) {
  outcome = co_await std::move(read);
  check(std::this_thread::get_id() == owner);
  ++calls;
}

async::task<void> fail_on_start(bool& started) {
  started = true;
  throw std::runtime_error("测试异常");
  co_return;
}
root observe_failure(async::task<void> operation, bool& propagated) {
  try {
    co_await std::move(operation);
  } catch (const std::runtime_error&) {
    propagated = true;
  }
}
} // namespace

int main(int argc, char** argv) {
  check(argc == 2);
  bool started{}, propagated{};
  auto lazy = fail_on_start(started);
  check(!started);
  auto failed = observe_failure(std::move(lazy), propagated);
  check(started && propagated && failed.frame.done());

  io::executor worker;
  check(worker.start().ok());
  auto service = std::make_shared<files::service>();
  auto backend = files::create_backend_native({worker, argv[1]});
  check(service->mount({"test://", {backend}, {}}).ok());
  std::optional<error> lifecycle;
  const auto complete = [&](error status) { lifecycle = status; };
  const auto drive = [&](auto ready) {
    while (!ready()) {
      check(service->dispatch_completions(16).ok());
      std::this_thread::yield();
    }
  };
  check(service->initialize(complete).ok());
  drive([&] { return lifecycle.has_value(); });
  check(lifecycle->ok());
  const auto owner = std::this_thread::get_id();
  unsigned calls = 0;
  std::optional<bytes_read> bytes;
  // 使用真实小文件。URI 及服务的临时持有者在任务启动前即可释放。
  std::string path = "test://range.bin";
  auto lease = service;
  auto read = io::read_range_async(std::move(lease), std::move(path), {3, 4});
  auto waiting = observe(std::move(read), bytes, owner, calls);
  check(!bytes && !waiting.frame.done());
  drive([&] { return bytes.has_value(); });
  check(calls == 1 && waiting.frame.done() &&
        **bytes == files::bytes{std::byte{'3'}, std::byte{'4'}, std::byte{'5'}, std::byte{'6'}});
  bytes.reset();
  auto missing =
      observe(io::read_range_async(service, "test://absent", {0, 1}), bytes, owner, calls);
  drive([&] { return bytes.has_value(); });
  check(calls == 2 && missing.frame.done() && bytes->error() == error::not_found);
  bytes.reset();
  auto invalid = observe(io::read_range_async(service, "test://range.bin", {UINT64_MAX, 2}), bytes,
                         owner, calls);
  check(calls == 3 && invalid.frame.done() && bytes->error() == error::invalid_argument);
  bytes.reset();
  {
    auto abandoned =
        observe(io::read_range_async(service, "test://range.bin", {0, 1}), bytes, owner, calls);
    check(!abandoned.frame.done());
  }
  std::optional<bytes_read> last;
  auto draining =
      observe(io::read_range_async(service, "test://range.bin", {0, 1}), last, owner, calls);
  lifecycle.reset();
  check(service->shutdown(complete).ok());
  drive([&] { return lifecycle.has_value(); });
  check(lifecycle->ok() && calls == 4 && !bytes && draining.frame.done() && last);
  check(*last ? **last == files::bytes{std::byte{'0'}} : last->error() == error::cancelled);
  check(worker.stop().ok());
}
