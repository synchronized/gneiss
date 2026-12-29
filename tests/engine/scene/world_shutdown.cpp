// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/async/completion.h>
#include <caors/execution/manual_executor.h>
#include <caors/platform/detection.h>
#include <gneiss/function/world/world.h>
#if !CAORS_PLATFORM_WEB
#include <barrier>
#include <thread>
#endif
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <source_location>
#include <utility>

namespace {
using namespace std::chrono_literals;

void check(bool condition, std::source_location where = std::source_location::current()) {
  if (!condition) {
    std::cerr << "生命周期检查失败，行号 " << where.line() << std::endl;
    std::abort();
  }
}

caors::task<int> read_asset(caors::shared_operation<int> source) { co_return *(co_await source); }

// 只在 Game 域读取已完成的拥有型结果。协程不捕获 World 或组件借用。
void shared_load(bool completion_first) {
  caors::manual_executor game{2};
  caors::async_runtime host;
  auto project = host.root_scope().make_child();
  auto assets = project.make_child();
  gneiss::world a{project, caors::executor_ref{game}};
  gneiss::world b{project, caors::executor_ref{game}};
  auto load = caors::make_completion<int>(assets);
  check(bool(load));
  a.set_paused(true);
  check(a.advance(50ms)->steps == 0 && b.advance(50ms)->steps == 3);
  auto first = a.spawn(read_asset(load->second));
  auto second = b.spawn(read_asset(load->second));
  check(first && second && game.poll() == 2);
  check(!first->ready() && !second->ready());

  if (completion_first)
    check(load->first.try_set_value(42));
  a.request_stop();
  a.request_stop();
  check(a.stopping() && !a.stopped() && !a.advance(1s));
  auto late = a.spawn(read_asset(load->second));
  check(!late && late.error() == caors::submit_error::closed);
  if (!completion_first) {
    check(game.poll() == 1 && first->cancelled() && a.stopped());
    check(!second->ready() && !load->second.ready() && !assets.empty());
    check(load->first.try_set_value(42));
  }
  check(!load->first.try_set_value(99));
  // 两个完成顺序均不需额外模拟帧。已赢得完成竞争的结果仍须消费。
  check(game.poll() == (completion_first ? 2u : 1u));
  check(first->ready() && second->ready() && a.stopped() && !b.stopping());
  if (completion_first)
    check(std::move(*first).get() == 42);
  check(std::move(*second).get() == 42);
  b.request_stop();
  check(b.stopped() && assets.empty() && host.drained());
  game.close();
  check(game.poll() == 0 && game.state() == caors::executor_state::stopped);
}

caors::task<void> increment(int& runs) {
  ++runs;
  co_return;
}

void retry_rejected_task() {
  caors::manual_executor game{1};
  caors::async_runtime host;
  gneiss::world a{host.root_scope(), caors::executor_ref{game}};
  gneiss::world b{host.root_scope(), caors::executor_ref{game}};
  int runs = 0;
  auto queued = a.spawn(increment(runs));
  auto pending = increment(runs);
  auto full = b.spawn(std::move(pending));
  check(queued && !full && full.error() == caors::submit_error::full);
  a.request_stop();
  check(game.poll() == 1 && queued->cancelled() && runs == 0 && a.stopped());
  auto closed = a.spawn(std::move(pending));
  check(!closed && closed.error() == caors::submit_error::closed);
  auto retry = b.spawn(std::move(pending));
  check(retry && game.poll() == 1 && retry->ready() && runs == 1);
  std::move(*retry).get();
  b.request_stop();
  check(b.stopped() && host.drained());
  game.close();
}
caors::task<void> resume_once(caors::shared_operation<void> wait, int& count) {
  co_await wait;
  ++count;
}

void frame_waits() {
  caors::manual_executor game{4};
  caors::async_runtime host;
  gneiss::world world{host.root_scope(), caors::executor_ref{game}, {.fixed_delta = 10ms}};
  world.set_paused(true);
  auto frame = world.next_frame();
  auto fixed = world.next_fixed_step();
  auto delayed = world.after_simulation(30ms);
  check(frame && fixed && delayed && !world.after_simulation(0ms));
  check(game.poll() == 0 && !frame->ready());
  check(!world.advance(-1ms) && !frame->ready());
  check(world.advance(1s)->steps == 0 && frame->ready() && !fixed->ready());
  world.set_paused(false);
  check(world.advance(5ms)->steps == 0 && !fixed->ready());
  check(world.advance(15ms)->steps == 2 && fixed->ready() && !delayed->ready());
  check(world.advance(10ms)->steps == 1 && delayed->ready());
  int count = 0;
  world.set_paused(true);
  auto waiting = world.spawn(resume_once(*world.next_fixed_step(), count));
  check(waiting && game.poll() == 1 && !waiting->ready());
  host.request_cancel();
  check(game.poll() == 1 && waiting->cancelled() && count == 0 && world.stopped());
  check(!world.next_frame() && host.drained());
  game.close();
}

#if !CAORS_PLATFORM_WEB
// 生产者仅竞争 Caors 的接纳入口，World 本身仍由 Game 域操作。
void race_admission() {
  caors::manual_executor game{8};
  caors::async_runtime host;
  int runs = 0, expected = 0;
  for (int i = 0; i < 64; ++i) {
    auto project = host.root_scope().make_child();
    auto jobs = project.make_child();
    auto sibling = host.root_scope().make_child();
    auto pending = increment(runs);
    std::barrier gate(2);
    std::jthread stop([&] {
      gate.arrive_and_wait();
      project.close();
      project.request_cancel();
    });
    gate.arrive_and_wait();
    auto result = jobs.spawn(std::move(pending), caors::executor_ref{game});
    stop.join();
    if (result) {
      check(game.poll() == 1 && result->cancelled());
    } else {
      check(result.error() == caors::submit_error::closed);
      auto retry = sibling.spawn(std::move(pending), caors::executor_ref{game});
      check(retry && game.poll() == 1 && retry->ready() && !retry->cancelled());
      std::move(*retry).get();
      ++expected;
    }
    check(runs == expected && project.empty() && host.drained());
  }
  game.close();
}
#endif
void parent_cancel() {
  caors::manual_executor game{1};
  caors::async_runtime host;
  auto project = host.root_scope().make_child();
  gneiss::world child{project, caors::executor_ref{game}};
  auto token = child.get_stop_token();
  check(!token.stop_requested());
  project.request_cancel();
#if !CAORS_PLATFORM_WEB
  std::jthread observer([token] { check(token.stop_requested()); });
#else
  check(token.stop_requested());
#endif
  check(child.stopped() && !child.advance(10ms));
  int runs = 0;
  auto pending = increment(runs);
  auto late = child.spawn(std::move(pending));
  check(!late && late.error() == caors::submit_error::closed);
  check(game.poll() == 0 && runs == 0 && host.drained());
  game.close();
}
} // namespace

int main() {
  shared_load(false);
  shared_load(true);
  retry_rejected_task();
  parent_cancel();
#if !CAORS_PLATFORM_WEB
  race_admission();
#endif
  frame_waits();
}
