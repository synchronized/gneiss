// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/function/ecs/access.h>
#include <list>
#include <mutex>
#include <stop_token>

namespace gneiss::ecs {
enum class admission { accepted, full, closed, empty };
// 仅持有邮箱。即使最后一个 World 借用已释放，旧入口也可安全拒绝新请求。
class endpoint {
  friend class scheduler;
  friend class entity_store;
  struct queues {
    std::list<command_buffer> commands;
    std::list<detail::mailbox> events;
  };
  struct inbox {
    std::mutex mutex;
    queues pending;
    bool closed{};
  };
  std::shared_ptr<inbox> state_;
  explicit endpoint(std::shared_ptr<inbox> state) : state_(std::move(state)) {}
  struct shutdown {
    std::shared_ptr<inbox> state;
    void operator()() const noexcept {
      queues discarded;
      {
        std::lock_guard lock(state->mutex);
        state->closed = true;
        discarded.commands.splice(discarded.commands.end(), state->pending.commands);
        discarded.events.splice(discarded.events.end(), state->pending.events);
      }
      // 释放负载可能重入 submit。Ticket 终结与析构都在锁外。
    }
  };
  void drain(queues& out, bool publish) const {
    std::lock_guard lock(state_->mutex);
    if (!publish)
      out.commands.splice(out.commands.end(), state_->pending.commands);
    if (publish)
      out.events.splice(out.events.end(), state_->pending.events);
  }

public:
  static constexpr std::size_t capacity = 256;
  endpoint() = default;
  bool operator==(const endpoint&) const = default;
  // 每批占一个席位。拒绝时保留原缓冲，允许调用者选择重试或取消。
  [[nodiscard]] admission submit(command_buffer&& buffer) const {
    if (!state_)
      return admission::closed;
    if (buffer.queue_.empty())
      return admission::empty;
    std::list<command_buffer> node(1);
    std::lock_guard lock(state_->mutex);
    if (state_->closed)
      return admission::closed;
    auto& q = state_->pending.commands;
    if (q.size() >= capacity)
      return admission::full;
    node.front().queue_.swap(buffer.queue_);
    q.splice(q.end(), node);
    return admission::accepted;
  }
  template <class T> [[nodiscard]] admission emit(T value) const {
    if (!state_)
      return admission::closed;
    std::list<detail::mailbox> node(1);
    auto payload = std::make_unique<detail::events<T>>();
    payload->values.push_back(std::move(value));
    node.front().emplace(typeid(T), std::move(payload));
    std::lock_guard lock(state_->mutex);
    if (state_->closed)
      return admission::closed;
    auto& q = state_->pending.events;
    if (q.size() >= capacity)
      return admission::full;
    q.splice(q.end(), node);
    return admission::accepted;
  }
};
}
