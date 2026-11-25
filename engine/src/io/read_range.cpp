// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/io/read_range.hpp>

namespace gneiss::io {
namespace {
// 服务只在所属线程分发；等待者的析构也在此线程，二者不会并发访问协程帧。
struct read_completion {
  std::coroutine_handle<> waiting;
  files::completion<files::bytes> outcome;
};

class range_read {
public:
  range_read(files::service& service, const std::string& uri, files::range range)
      : service_(service), uri_(uri), range_(range) {}
  range_read(const range_read&) = delete;
  ~range_read() {
    if (request_.value && state_->waiting)
      (void)service_.cancel(request_);
  }
  bool await_ready() const noexcept { return false; }
  bool await_suspend(std::coroutine_handle<> caller) {
    state_->waiting = caller;
    const auto submitted = service_.read_range(
        uri_, range_,
        [weak = std::weak_ptr{state_}](files::completion<files::bytes> completed) {
          if (auto alive = weak.lock()) {
            alive->outcome = std::move(completed);
            std::exchange(alive->waiting, {}).resume();
          }
        },
        request_);
    if (submitted.failed()) {
      state_->outcome.status = submitted;
      state_->waiting = {};
    }
    return submitted.ok();
  }
  result<files::bytes> await_resume() {
    if (state_->outcome.status.failed())
      return state_->outcome.status;
    if (state_->outcome.data.size() != range_.size)
      return error::io;
    return std::move(state_->outcome.data);
  }

private:
  files::service& service_;
  const std::string& uri_;
  files::range range_;
  files::request_id request_{};
  std::shared_ptr<read_completion> state_ = std::make_shared<read_completion>();
};
} // namespace

async::task<result<files::bytes>> read_range_async(std::shared_ptr<files::service> service,
                                                   std::string uri, files::range range) {
  if (!service)
    co_return error::invalid_argument;
  co_return co_await range_read{*service, uri, range};
}
} // namespace gneiss::io
