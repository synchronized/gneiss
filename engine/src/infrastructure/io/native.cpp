// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <array>
#include <caors/async/completion.h>
#include <caors/profiling/profiling.h>
#include <gneiss/infrastructure/io/native.h>
#include <list>
#include <mutex>
#include <sys/stat.h>
#include <system_error>
#include <thread>
#include <uv.h>

namespace gneiss::io {
// 请求只在入队时跨线程转移。描述符和请求槽只由循环线程操作。
struct native_loop::worker : std::enable_shared_from_this<worker> {
  struct record {
    uv_file fd{-1};
  };
  using lease = std::shared_ptr<record>;
  struct request {
    std::string path;
    std::size_t count{};
    std::uint64_t offset{};
    lease file;
    std::optional<caors::completion_source<result<file_handle>>> opened;
    std::optional<caors::completion_source<result<bytes>>> read;
    priority rank{priority::normal};
    std::stop_token stop;
  };
  struct slot {
    worker* owner{};
    uv_fs_t fs{};
    std::optional<request> work;
    std::array<char, 65536> scratch{};
    bool releasing{};
  };
  std::shared_ptr<limits> state;
  uv_loop_t loop{};
  uv_async_t wake{};
  std::mutex mutex;
  std::list<request> pending;
  unsigned bypasses{};
  std::atomic_bool closing{}, drained{}, close_failed{};
  std::thread thread;
  std::array<lease, 64> records{};
  std::array<slot, 4> slots{};

  template <class T>
  static caors::task<result<T>> execute(std::weak_ptr<worker> owner, request job) {
    auto backend = owner.lock();
    if (!backend)
      co_return caors::unexpected{error::closed};
    auto& host = co_await caors::this_coro::runtime{};
    auto pair = caors::make_completion<result<T>>(host);
    if (!pair)
      co_return caors::unexpected{error::closed};
    auto token = co_await caors::this_coro::cancellation_token{};
    job.stop = token;
    if constexpr (std::is_same_v<T, bytes>)
      job.read.emplace(std::move(pair->first));
    else
      job.opened.emplace(std::move(pair->first));
    auto accepted = backend->submit(std::move(job));
    backend.reset();
    if (!accepted)
      co_return caors::unexpected{accepted.error()};
    auto value = co_await pair->second.observe();
    if (!value)
      co_return caors::unexpected{token.stop_requested() ? error::cancelled : error::failed};
    co_return **value;
  }
  struct input final : source {
    std::weak_ptr<worker> owner;
    lease file;
    ~input() override {
      file.reset();
      if (auto backend = owner.lock()) {
        std::lock_guard lock(backend->mutex);
        if (!backend->closing)
          uv_async_send(&backend->wake);
      }
    }
    read_task read_some(std::uint64_t offset, std::size_t count, priority hint) const override {
      request job;
      job.file = file;
      job.offset = offset;
      job.rank = hint;
      job.count = count;
      return execute<bytes>(owner, std::move(job));
    }
  };
  static caors::task<result<file_handle>> open(std::weak_ptr<worker> owner, std::string path,
                                               std::size_t limit) {
    request job;
    job.path = std::move(path);
    job.count = limit;
    return execute<file_handle>(owner, std::move(job));
  }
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
        CAORS_PROFILE_THREAD("Gneiss IO");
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

  // 每个槽独占一个请求及其写入区，物理回调完成前不会重用。
  void finish(slot& s, error reason) {
    auto& job = *s.work;
    if (job.opened)
      (void)job.opened->try_set_value(result<file_handle>{caors::unexpected{reason}});
    else
      (void)job.read->try_set_value(result<bytes>{caors::unexpected{reason}});
    recycle(s);
  }
  void report_slots() const {
    CAORS_PROFILE_PLOT("io.native.active_slots",
                       std::count_if(slots.begin(), slots.end(),
                                     [](const auto& item) { return bool(item.work); }));
  }
  void recycle(slot& s) {
    s.work.reset();
    report_slots();
    s.releasing = false;
    uv_async_send(&wake);
  }
  static slot& complete(uv_fs_t* op) {
    auto& s = *static_cast<slot*>(op->data);
    uv_fs_req_cleanup(op);
    return s;
  }
  void submitted(slot& s, int status) {
    if (status < 0) {
      uv_fs_req_cleanup(&s.fs);
      finish(s, status == UV_ENOENT ? error::not_found : error::failed);
    }
  }
  bool cancelled(slot& s) const {
    return closing || state->closed || s.work->stop.stop_requested();
  }
  void start(slot& s) {
    CAORS_PROFILE_DETAIL_SCOPE("io.native.submit");
    report_slots();
    auto& job = *s.work;
    if (cancelled(s))
      return finish(s, closing || state->closed ? error::closed : error::cancelled);
    if (job.read) {
      auto buf = uv_buf_init(s.scratch.data(),
                             static_cast<unsigned>(std::min(job.count, s.scratch.size())));
      submitted(s, uv_fs_read(&loop, &s.fs, job.file->fd, &buf, 1, static_cast<int64_t>(job.offset),
                              [](uv_fs_t* op) {
                                auto n = op->result;
                                auto& current = complete(op);
                                current.owner->read_done(current, n);
                              }));
      return;
    }
    auto it = std::find(records.begin(), records.end(), nullptr);
    if (it == records.end())
      return finish(s, error::busy);
    if (job.path.empty() || job.path.find('\0') != std::string::npos)
      return finish(s, error::invalid);
    *it = job.file = std::make_shared<record>();
    // 避免在确认普通文件之前因命名管道没有写端而挂住关闭。
    submitted(s, uv_fs_open(&loop, &s.fs, job.path.c_str(), UV_FS_O_RDONLY | UV_FS_O_NONBLOCK, 0,
                            [](uv_fs_t* op) {
                              auto fd = op->result;
                              auto& current = complete(op);
                              auto& self = *current.owner;
                              if (fd == UV_ECANCELED)
                                return self.finish(current, error::cancelled);
                              if (fd < 0)
                                return self.finish(current, fd == UV_ENOENT ? error::not_found
                                                                            : error::failed);
                              current.work->file->fd = static_cast<uv_file>(fd);
                              self.stat_file(current);
                            }));
  }
  void stat_file(slot& s) {
    if (cancelled(s))
      return finish(s, error::cancelled);
    submitted(s, uv_fs_fstat(&loop, &s.fs, s.work->file->fd, [](uv_fs_t* op) {
                auto ok = op->result >= 0;
                auto info = ok ? op->statbuf : uv_stat_t{};
                auto& current = complete(op);
                auto& self = *current.owner;
                if (!ok)
                  return self.finish(current,
                                     self.cancelled(current) ? error::cancelled : error::failed);
                if (self.cancelled(current))
                  return self.finish(current, error::cancelled);
                if ((info.st_mode & S_IFMT) != S_IFREG)
                  return self.finish(current, error::unsupported);
                if (info.st_size > current.work->count || info.st_size > INT64_MAX)
                  return self.finish(current, error::limit);
                auto backend = std::make_shared<input>();
                backend->owner = self.weak_from_this();
                backend->file = current.work->file;
                (void)current.work->opened->try_set_value(
                    result<file_handle>{file_handle{self.state, std::move(backend), info.st_size}});
                self.recycle(current);
              }));
  }
  void read_done(slot& s, std::int64_t n) {
    if (cancelled(s))
      return finish(s, error::cancelled);
    if (n < 0)
      return finish(s, error::failed);
    caors::byte_buffer output(state->budget);
    auto size = static_cast<std::size_t>(n);
    if (!output.try_reserve(size))
      return finish(s, error::budget);
    output.append(std::as_bytes(std::span{s.scratch.data(), size}));
    auto frozen = std::move(output).freeze();
    if (!frozen)
      return finish(s, error::budget);
    (void)s.work->read->try_set_value(result<bytes>{std::move(*frozen)});
    recycle(s);
  }
  void release(slot& s, lease& file) {
    auto fd = file->fd;
    file.reset();
    if (fd < 0)
      return;
    s.releasing = true;
    if (uv_fs_close(&loop, &s.fs, fd, [](uv_fs_t* op) {
          auto failed = op->result < 0;
          auto& current = complete(op);
          if (failed)
            current.owner->close_failed = true;
          current.owner->recycle(current);
        }) < 0) {
      uv_fs_req_cleanup(&s.fs);
      // 仅异步提交未被接纳时同步关闭，回调报错时数值可能已复用，不可重试。
      if (uv_fs_close(&loop, &s.fs, fd, nullptr) < 0)
        close_failed = true;
      uv_fs_req_cleanup(&s.fs);
      recycle(s);
    }
  }
  void pump() {
    bool stopping;
    {
      std::lock_guard lock(mutex);
      stopping = closing;
    }
    bool active = false;
    for (auto& s : slots) {
      if (!s.work)
        continue;
      active = true;
      if (cancelled(s))
        (void)uv_cancel(reinterpret_cast<uv_req_t*>(&s.fs));
    }
    for (auto& s : slots) {
      if (s.work || s.releasing)
        continue;
      s.owner = this;
      s.fs.data = &s;
      // 正常运行时仅回收最后一个使用者已离开的记录。关闭时先排空读写。
      for (auto& file : records) {
        if (file && (file.use_count() == 1 || (stopping && !active))) {
          release(s, file);
          if (s.releasing)
            break;
        }
      }
      if (s.releasing)
        continue;
      {
        std::lock_guard lock(mutex);
        if (pending.empty())
          continue;
        // 同级按提交顺序。队首最多被后来的请求越过八次。
        auto next = pending.begin();
        if (!stopping && bypasses < 8)
          next =
              std::max_element(pending.begin(), pending.end(),
                               [](const request& a, const request& b) { return a.rank < b.rank; });
        bypasses = next == pending.begin() ? 0 : bypasses + 1;
        s.work.emplace(std::move(*next));
        pending.erase(next);
      }
      start(s);
    }
    if (!stopping)
      return;
    for (auto& s : slots)
      if (s.work || s.releasing)
        return;
    for (auto& file : records)
      if (file)
        return;
    std::lock_guard lock(mutex);
    if (pending.empty())
      uv_close(reinterpret_cast<uv_handle_t*>(&wake), nullptr);
  }
};
native_loop::native_loop(runtime& owner) : loop_(std::make_shared<worker>(owner.state())) {}
native_loop::~native_loop() {
  close();
  loop_->thread.join();
}
void native_loop::close() noexcept { loop_->close(); }
bool native_loop::close_failed() const noexcept { return loop_->close_failed; }
bool native_loop::stopped() const noexcept { return loop_->drained; }
native_loop::opener native_loop::open_file() const {
  return [owner = std::weak_ptr<worker>(loop_)](std::string path, std::size_t limit) {
    return worker::open(owner, std::move(path), limit);
  };
}
} // namespace gneiss::io
