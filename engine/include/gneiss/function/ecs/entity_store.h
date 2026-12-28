// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/function/ecs/endpoint.h>
#include <stop_token>

namespace gneiss::ecs {
enum class failure { none, dependency, missing_binding, submission, system, transform, stopped };

/// World 的实体、组件和结构命令入口。仅 Game 线程访问，跨线程提交使用 requests()。
class entity_store : public storage {
  friend class scheduler;
  std::stop_token stop_;
  endpoint requests_{std::make_shared<endpoint::inbox>()};
  std::stop_callback<endpoint::shutdown> cancel_{stop_, endpoint::shutdown{requests_.state_}};
  guard* playing_{};
  detail::publications update_events_;
  failure error_{};
  explicit entity_store(std::stop_token stop) : stop_(stop) {}
  ~entity_store() = default;
  bool ready() const {
    return at_structural_boundary() && error_ == failure::none && !stop_.stop_requested();
  }

public:
  /// 当前是否可在系统执行、组件借用及命令回放之外修改结构。查询不预留窗口。
  [[nodiscard]] bool at_structural_boundary() const noexcept { return idle() && !playing_; }
  [[nodiscard]] endpoint requests() const { return requests_; }
  /// 同步回放并传播姿态。返回失败时仍须检查各命令的 Ticket，已提交的事务不会撤销。
  bool commit(command_buffer& buffer) {
    if (!ready())
      return false;
    guard playback(playing_);
    buffer.flush(*this, stop_, update_events_);
    return propagate();
  }
};
}
