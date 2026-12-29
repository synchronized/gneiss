// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "service.h"
#include <gneiss/application/application.h>

namespace gneiss {
// 仅在 Game 域的同步调用期间使用。任务归原 World，服务不持有回调。
inline rendering::task_admission render_tasks(world& owner) {
  auto submit = [&owner](auto&& task) { return owner.spawn(std::move(task)); };
  return {!owner.stopping() && !owner.faulted(), submit, submit, submit, submit};
}

// 宿主为项目和服务持有一张绑定表。先解绑再销毁 World，服务晚于表销毁。
class render_bindings {
  using service = rendering::service;
  project_host& project_;
  service& target_;
  std::map<world*, service::binding> active_;

public:
  render_bindings(project_host& project, service& target) : project_(project), target_(target) {}
  render_bindings(const render_bindings&) = delete;
  ~render_bindings() {
    for (const auto& entry : active_)
      target_.detach(entry.second);
  }
  service::binding attach(world& owner) {
    if (!project_.owns(owner) || owner.stopping() || owner.faulted())
      return {};
    auto [it, added] = active_.try_emplace(&owner);
    if (!added)
      return {};
    auto key = target_.attach(owner.get_stop_token());
    if (!key)
      active_.erase(it);
    else
      it->second = key;
    return key;
  }
  bool detach(world& owner) {
    auto entry = active_.extract(&owner);
    return !entry.empty() && target_.detach(entry.mapped());
  }
};
}
