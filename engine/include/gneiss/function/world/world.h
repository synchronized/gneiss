// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#ifndef GNEISS_FUNCTION_WORLD_WORLD_H_
#define GNEISS_FUNCTION_WORLD_WORLD_H_

#include <caors/async/completion.h>
#include <cstddef>
#include <gneiss/function/world/simulation_clock.h>
#include <list>
#include <memory>
#include <stop_token>
#include <utility>

namespace gneiss {
namespace ecs {
class entity_store;
class scheduler;
}

/// 每个 World 独占模拟时钟和任务域。父域与 Game 执行器由宿主持有，须活过本对象。
/// 在 Game 域推进、停止和提交结果。关闭后由宿主继续驱动执行器，排空后才能销毁。
class world final {
public:
  world(caors::scope& project, caors::executor_ref game, simulation_config config = {});
  ~world();
  world(const world&) = delete;
  world& operator=(const world&) = delete;
  /// 在 Game 线程借用本世界的实体存储，停止后拒绝新操作。借用止于世界销毁。
  ecs::entity_store& entities() noexcept;
  /// 在 Game 线程注册系统、配置执行依赖和查询调度诊断。借用止于世界销毁。
  ecs::scheduler& systems() noexcept { return *ecs_; }

  void set_paused(bool paused) noexcept { clock_.set_paused(paused); }

  [[nodiscard]] std::optional<simulation_frame> advance(simulation_clock::seconds delta,
                                                        double scale = 1.0) noexcept {
    return advance_frame(delta, scale, waits_.size());
  }

  using wait_result = caors::result<caors::shared_operation<void>, caors::submit_error>;

  // 在 Game 域注册。更新期间新登记的等待最早在下一帧完成，单独轮询不会推进时间。
  [[nodiscard]] wait_result next_frame() { return schedule(trigger::frame, {}); }
  [[nodiscard]] wait_result next_fixed_step() { return schedule(trigger::fixed, {}); }

  // 仅计算已执行的模拟步，暂停和丢弃的积压不消耗等待时间。
  [[nodiscard]] wait_result after_simulation(simulation_clock::seconds delay) {
    auto deadline = clock_.elapsed() + delay;
    if (!std::isfinite(deadline.count()) || delay.count() <= 0 || deadline <= clock_.elapsed())
      return caors::unexpected{caors::submit_error::invalid};
    return schedule(trigger::time, deadline);
  }

  // 只接纳本 World 的工作。共享生产者由独立的资产域持有。
  // 队列满或停止接纳时，调用者仍保有未启动的任务。
  template <typename T> [[nodiscard]] auto spawn(caors::task<T>&& task) {
    // 父域可只传播取消，此时 Caors 仍允许注册新任务。
    if (stopping() || faulted_)
      tasks_.close();
    return tasks_.spawn(std::move(task), game_);
  }

  void request_stop() noexcept {
    if (std::exchange(requesting_stop_, true))
      return;
    tasks_.close();
    tasks_.request_cancel();
    waits_.clear();
    close_ecs();
    requesting_stop_ = false;
  }

  [[nodiscard]] bool faulted() const noexcept { return faulted_; }
  /// 在 Game 域取得只读停止令牌。副本可跨线程查询，不延长 World 寿命，也不表示排空完成。
  [[nodiscard]] std::stop_token get_stop_token() const noexcept { return tasks_.get_stop_token(); }
  [[nodiscard]] bool stopping() const noexcept { return get_stop_token().stop_requested(); }

  /// 在 Game 域查询。取消回调、系统更新和组件借用退出前不能销毁 World。
  [[nodiscard]] bool stopped() const noexcept;

private:
  friend class project_host;
  // 宿主在首个系统运行前统一截取等待范围，独立 World 在 advance 入口截取。
  void prepare_host_frame() noexcept { frame_wait_count_ = waits_.size(); }
  [[nodiscard]] bool advance_host_frame(simulation_clock::seconds delta) noexcept {
    return advance_frame(delta, 1.0, frame_wait_count_).has_value();
  }

  std::optional<simulation_frame> advance_frame(simulation_clock::seconds delta, double scale,
                                                std::size_t eligible) noexcept {
    if (stopping() || advancing_ || faulted_)
      return std::nullopt;
    advancing_ = true;
    struct reset {
      bool& flag;
      ~reset() { flag = false; }
    } done{advancing_};
    auto frame = clock_.advance(delta, scale);
    if (!frame)
      return std::nullopt;
    if (!update(*frame, delta.count())) {
      faulted_ = !stopping();
      // 故障后不再有新帧。先摘下等待者，避免完成回调重入修改同一链表。
      auto cancelled = std::move(waits_);
      return std::nullopt;
    }
    waits_.remove_if([&](const pending_wait& wait) {
      if (!eligible)
        return false;
      --eligible;
      if (wait.kind == trigger::fixed && !frame->steps)
        return false;
      if (wait.kind == trigger::time && clock_.elapsed() < wait.deadline)
        return false;
      (void)wait.source.try_set_value();
      return true;
    });
    return frame;
  }

  enum class trigger { frame, fixed, time };

  struct pending_wait {
    trigger kind;
    simulation_clock::seconds deadline;
    caors::completion_source<void> source;
    struct cancel {
      caors::completion_source<void>& source;
      void operator()() const noexcept { (void)source.try_set_cancelled(); }
    };
    // 必须先注销回调再释放完成源。节点地址在整个等待期间保持稳定。
    std::stop_callback<cancel> cancellation;

    pending_wait(trigger kind_in, simulation_clock::seconds due,
                 caors::completion_source<void>&& producer, std::stop_token token)
        : kind(kind_in), deadline(due), source(std::move(producer)),
          cancellation(token, cancel{source}) {}
  };

  wait_result schedule(trigger kind, simulation_clock::seconds deadline) {
    if (stopping() || faulted_)
      return caors::unexpected{caors::submit_error::closed};
    auto pair = caors::make_completion<void>(tasks_);
    if (!pair)
      return caors::unexpected{pair.error()};
    waits_.emplace_back(kind, deadline, std::move(pair->first), tasks_.get_stop_token());
    return std::move(pair->second);
  }

  bool update(const simulation_frame&, double) noexcept;
  void close_ecs() noexcept;
  simulation_clock clock_;
  caors::executor_ref game_;
  caors::scope tasks_;
  std::list<pending_wait> waits_;
  std::size_t frame_wait_count_{};
  double fixed_;
  bool advancing_{}, requesting_stop_{}, faulted_{};
  std::unique_ptr<ecs::scheduler> ecs_;
};
} // namespace gneiss

#endif
