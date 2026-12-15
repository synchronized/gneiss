// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#ifndef GNEISS_FUNCTION_WORLD_WORLD_RUNTIME_HPP_
#define GNEISS_FUNCTION_WORLD_WORLD_RUNTIME_HPP_

#include "function/world/simulation_clock.hpp"
#include <caors/async/runtime.h>
#include <utility>

namespace gneiss {

// 每个 World 独占模拟时钟和任务域。父域与 Game 执行器由宿主持有，须活过本对象。
// 在 Game 域推进、停止和提交结果。关闭后由宿主继续驱动执行器，排空后才能销毁。
class world_runtime final {
public:
  world_runtime(caors::scope& project, caors::executor_ref game, simulation_config config = {})
      : clock_(config), game_(game), tasks_(project.make_child()) {}

  void set_paused(bool paused) noexcept { clock_.set_paused(paused); }

  [[nodiscard]] std::optional<simulation_frame> advance(simulation_clock::seconds delta,
                                                        double scale = 1.0) noexcept {
    if (stopping())
      return std::nullopt;
    return clock_.advance(delta, scale);
  }

  // 只接纳本 World 的工作。共享生产者由独立的资产域持有。
  // 队列满或停止接纳时，调用者仍保有未启动的任务。
  template <typename T> [[nodiscard]] auto spawn(caors::task<T>&& task) {
    // 父域可只传播取消，此时 Caors 仍允许注册新任务。
    if (stopping())
      tasks_.close();
    return tasks_.spawn(std::move(task), game_);
  }

  void request_stop() noexcept {
    tasks_.close();
    tasks_.request_cancel();
  }

  [[nodiscard]] bool stopping() const noexcept { return tasks_.get_stop_token().stop_requested(); }

  [[nodiscard]] bool stopped() const noexcept { return stopping() && tasks_.empty(); }

private:
  simulation_clock clock_;
  caors::executor_ref game_;
  caors::scope tasks_;
};
} // namespace gneiss

#endif
