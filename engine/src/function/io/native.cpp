// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/io/native.hpp"
#include <array>
#include <caors/async/completion.h>
#include <deque>
#include <system_error>
#include <thread>
#include <uv.h>

namespace gneiss::io {
namespace {
using opened = result<file_handle>;
struct request {
  std::string path;
  std::size_t limit;
  caors::completion_source<opened> done;
  std::stop_token stop;
};
bool safe_component(std::string name) {
  if (name.empty() || name.back() == '.' || name.back() == ' ' ||
      name.find_first_of("<>:\"|?*\\/") != name.npos)
    return false;
  name = name.substr(0, name.find('.'));
  while (!name.empty() && name.back() == ' ')
    name.pop_back();
  for (auto& c : name)
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>(c - 'a' + 'A');
  if (name == "CON" || name == "PRN" || name == "AUX" || name == "NUL" || name == "CONIN$" ||
      name == "CONOUT$")
    return false;
  if (name.starts_with("COM") || name.starts_with("LPT")) {
    auto n = name.substr(3);
    if ((n.size() == 1 && n[0] >= '0' && n[0] <= '9') || n == "¹" || n == "²" || n == "³")
      return false;
  }
  return true;
}
}

// 单个 loop 顺序执行 Open → 多次 Read → Close。唤醒可以合并，队列保存所有已接纳请求。
struct native_loop::worker {
  std::shared_ptr<limits> state;
  uv_loop_t loop{};
  uv_async_t wake{};
  uv_fs_t fs{};
  std::mutex mutex;
  std::deque<request> pending;
  std::atomic_bool closing{}, drained{};
  std::thread thread;
  std::optional<request> active;
  uv_file fd{-1};
  std::array<char, 65536> scratch{};
  std::optional<caors::byte_buffer> output;
  std::optional<error> failure;

  explicit worker(std::shared_ptr<limits> s) : state(std::move(s)) {
    if (uv_loop_init(&loop) < 0)
      throw std::runtime_error("无法初始化 IO 循环");
    wake.data = this;
    if (uv_async_init(&loop, &wake,
                      [](uv_async_t* handle) { static_cast<worker*>(handle->data)->pump(); }) < 0) {
      uv_loop_close(&loop);
      throw std::runtime_error("无法初始化 IO 唤醒");
    }
    try {
      thread = std::thread([this] {
        uv_run(&loop, UV_RUN_DEFAULT);
        if (uv_loop_close(&loop) != 0)
          std::terminate();
        drained = true;
      });
    } catch (...) {
      uv_close(reinterpret_cast<uv_handle_t*>(&wake), nullptr);
      uv_run(&loop, UV_RUN_DEFAULT);
      uv_loop_close(&loop);
      throw;
    }
  }
  void close() {
    std::lock_guard lock(mutex);
    if (!closing.exchange(true))
      uv_async_send(&wake);
  }
  ~worker() {
    close();
    thread.join();
  }
  result<void> submit(request work) {
    std::lock_guard lock(mutex);
    if (closing || state->closed)
      return caors::unexpected{error::closed};
    if (pending.size() >= 32)
      return caors::unexpected{error::busy};
    pending.push_back(std::move(work));
    if (uv_async_send(&wake) < 0) {
      pending.pop_back();
      return caors::unexpected{error::failed};
    }
    return {};
  }
  bool cancelled() const { return closing || state->closed || active->stop.stop_requested(); }
  void pump() {
    if (active)
      return;
    {
      std::lock_guard lock(mutex);
      if (pending.empty()) {
        if (closing && !uv_is_closing(reinterpret_cast<uv_handle_t*>(&wake)))
          uv_close(reinterpret_cast<uv_handle_t*>(&wake), nullptr);
        return;
      }
      active.emplace(std::move(pending.front()));
      pending.pop_front();
    }
    if (cancelled())
      return finish(error::closed);
    output.emplace(state->budget);
    fs.data = this;
    int rc = uv_fs_open(&loop, &fs, active->path.c_str(), UV_FS_O_RDONLY, 0, [](uv_fs_t* op) {
      auto& self = *static_cast<worker*>(op->data);
      auto value = op->result;
      uv_fs_req_cleanup(op);
      if (value < 0)
        return self.finish(value == UV_ENOENT ? error::not_found : error::failed);
      self.fd = static_cast<uv_file>(value);
      self.read();
    });
    if (rc < 0) {
      uv_fs_req_cleanup(&fs);
      finish(error::failed);
    }
  }
  void read() {
    if (cancelled())
      return release(error::closed);
    const auto left = active->limit - output->size();
    auto buf = uv_buf_init(scratch.data(),
                           static_cast<unsigned>(std::min(left ? left : 1, scratch.size())));
    fs.data = this;
    auto rc = uv_fs_read(&loop, &fs, fd, &buf, 1, -1, [](uv_fs_t* op) {
      auto& self = *static_cast<worker*>(op->data);
      auto value = op->result;
      uv_fs_req_cleanup(op);
      if (value < 0)
        return self.release(error::failed);
      if (!value)
        return self.release({});
      auto n = static_cast<std::size_t>(value);
      if (n > self.active->limit - self.output->size())
        return self.release(error::limit);
      if (!reserve_for_append(*self.output, n, self.active->limit))
        return self.release(error::budget);
      self.output->append(std::as_bytes(std::span{self.scratch.data(), n}));
      self.read();
    });
    if (rc < 0) {
      uv_fs_req_cleanup(&fs);
      release(error::failed);
    }
  }
  void release(std::optional<error> reason) {
    failure = reason;
    fs.data = this;
    auto rc = uv_fs_close(&loop, &fs, fd, [](uv_fs_t* op) {
      auto& self = *static_cast<worker*>(op->data);
      if (op->result < 0)
        self.failure = error::failed;
      uv_fs_req_cleanup(op);
      self.fd = -1;
      self.finish(self.failure);
    });
    if (rc < 0) {
      uv_fs_req_cleanup(&fs);
      uv_fs_close(&loop, &fs, fd, nullptr);
      uv_fs_req_cleanup(&fs);
      fd = -1;
      finish(error::failed);
    }
  }
  void finish(std::optional<error> reason) {
    if (cancelled())
      reason = error::closed;
    if (!reason) {
      auto frozen = std::move(*output).freeze();
      if (frozen)
        (void)active->done.try_set_value(opened{file_handle::memory(state, std::move(*frozen))});
      else
        reason = error::budget;
    }
    if (reason)
      (void)active->done.try_set_value(opened{caors::unexpected{*reason}});
    output.reset();
    active.reset();
    // 另起一轮消费，避免连续取消或提交失败时递归调用。
    uv_async_send(&wake);
  }
};

struct native_loop::directory_source final : vfs::provider {
  std::weak_ptr<worker> owner;
  std::filesystem::path root;
  std::size_t limit{};
  vfs::open_task open(std::string path) const override {
    auto local = vfs::relative_path(path);
    if (!local || *local != path)
      co_return caors::unexpected{error::invalid};
    for (std::size_t i = 0; i < path.size();) {
      auto end = path.find('/', i);
      if (!safe_component(path.substr(i, end - i)))
        co_return caors::unexpected{error::invalid};
      if (end == path.npos)
        break;
      i = end + 1;
    }
    auto loop = owner.lock();
    if (!loop)
      co_return caors::unexpected{error::closed};
    auto& host = co_await caors::this_coro::runtime{};
    auto pair = caors::make_completion<opened>(host);
    if (!pair)
      co_return caors::unexpected{error::closed};
    auto token = co_await caors::this_coro::cancellation_token{};
    auto full = (root / std::filesystem::path{std::u8string(path.begin(), path.end())}).u8string();
    auto accepted =
        loop->submit({std::string(full.begin(), full.end()), limit, std::move(pair->first), token});
    if (!accepted)
      co_return caors::unexpected{accepted.error()};
    auto result = co_await pair->second.observe();
    if (!result)
      co_return caors::unexpected{token.stop_requested() ? error::cancelled : error::failed};
    co_return **result;
  }
};
native_loop::native_loop(runtime& owner) : loop_(std::make_shared<worker>(owner.state())) {}
native_loop::~native_loop() { close(); }
void native_loop::close() noexcept { loop_->close(); }
bool native_loop::stopped() const noexcept { return loop_->drained; }
vfs::mount_source native_loop::directory(std::filesystem::path root, std::size_t limit) {
  if (!root.is_absolute())
    return {};
  auto provider = std::make_shared<directory_source>();
  provider->owner = loop_;
  provider->root = std::move(root);
  provider->limit = limit;
  return provider;
}
} // namespace gneiss::io
