// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../../../examples/support/scope_exit.hpp"
#include "../../support/engine_registry.hpp"
#include "../../support/value_result.hpp"
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/tasks/scheduler.hpp>

#include "../../support/async_application.hpp"
#include "../../support/render_scene.hpp"
#include <gneiss/engine/function/application/application.hpp>
#include <gneiss/engine/function/asset/asset_manager.hpp>
#include <gneiss/engine/function/input/service.hpp>
#include <gneiss/engine/function/render/service.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
using clock_type = std::chrono::steady_clock;
using namespace std::chrono_literals;
std::int64_t now_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(clock_type::now().time_since_epoch())
      .count();
}
// Windows 线程 CPU 计数粒度可能比墙钟粗；失败用 -1 表示，不能当作零开销。
std::int64_t thread_cpu_ns() {
  FILETIME created{};
  FILETIME exited{};
  FILETIME kernel{};
  FILETIME user{};
  if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user) == 0) {
    return -1;
  }
  const auto ticks = [](FILETIME value) {
    return (static_cast<std::uint64_t>(value.dwHighDateTime) << 32U) | value.dwLowDateTime;
  };
  return static_cast<std::int64_t>((ticks(kernel) + ticks(user)) * 100U);
}
std::int64_t thread_cycles() {
  ULONG64 cycles{};
  return QueryThreadCycleTime(GetCurrentThread(), &cycles) != 0 ? static_cast<std::int64_t>(cycles)
                                                                : -1;
}
struct probe_sample {
  unsigned index{};
  std::int64_t sent_ns{}, received_ns{};
  std::int64_t cpu_ns{-1};
  std::int64_t cpu_cycles{-1};
  [[nodiscard]] std::int64_t duration() const { return received_ns - sent_ns; }
};
// 仅保留最慢的探针，热路径不分配内存；时间原点与引擎分段采样一致。
struct probe_trace {
  std::array<probe_sample, 16> samples{};
  void record(probe_sample sample) {
    auto shortest = std::ranges::min_element(samples, {}, &probe_sample::duration);
    if (sample.duration() > shortest->duration()) {
      *shortest = sample;
    }
  }
  void write(std::ostream& output, const char* kind) const {
    for (const auto& sample : samples) {
      if (sample.index != 0U) {
        output << kind << ',' << sample.index << ',' << sample.sent_ns << ',' << sample.received_ns
               << ',' << static_cast<double>(sample.duration()) / 1e6 << ',' << sample.cpu_ns << ','
               << sample.cpu_cycles << '\n';
      }
    }
  }
};
struct response_context {
  gneiss::world* world{};
  std::atomic_int64_t key_sent, task_finished, close_sent;
  std::atomic_uint sent, keys, tasks;
  std::atomic_bool failed, stopped;
  std::mutex mutex;
  std::condition_variable received;
  std::vector<double> key_ms, task_ms;
  double close_ms{};
  // 由发送线程写入，join 后输出；未消费的超时探针不在已完成样本最大值内。
  bool probe_timed_out{};
  double timed_out_probe_ms{};
  bool stall{};
  bool trace{};
  probe_trace key_trace, task_trace, scene_trace;
  unsigned scene_updates{};
  std::atomic_bool scene_ready{true};
  gneiss::asset_request<gneiss::scene> scene_request;
  gneiss::asset_batch_request visuals;
  std::uint64_t nodes{}, resources{};
  clock_type::time_point deadline = clock_type::now() + 10s;
  // 调度器先于被探针任务引用的状态销毁，异常退出也会先等待任务结束。
  gneiss::tasks::scheduler scheduler{{.workers = 1U}};
  gneiss::tasks::scope scope = scheduler.make_scope();
};
gneiss::error advance_scene(gneiss::app::application& app, response_context& state) {
  using namespace gneiss;
  if (state.scene_ready)
    return error::success;
  if (state.scene_request) {
    const auto status = state.scene_request.status();
    if (status == error::not_ready)
      return error::success;
    if (status.failed())
      return status;
    auto content = state.scene_request.snapshot();
    auto loaded = state.scene_request.take();
    if (!loaded)
      return loaded.error().error;
    if (!content)
      return error::invalid_state;
    auto activated = gneiss::test_support::activate_scene(app, *state.world, *content);
    if (!activated)
      return activated.error();
    state.nodes = activated->instance.node_count;
    state.visuals = std::move(activated->visuals);
  }
  // 探针覆盖视觉加载全过程；实例化完成不代表依赖批次已完成。
  if (state.visuals) {
    if (!state.visuals.ready())
      return error::success;
    auto completed = state.visuals.take();
    if (!completed)
      return completed.error();
    if (completed->result.failed())
      return completed->result;
  }
  state.resources = app.render().live_resource_count();
  state.scene_ready = true;
  return error::success;
}

gneiss::error advance_scene_observed(gneiss::app::application& app, response_context& state) {
  if (!state.trace) {
    return advance_scene(app, state);
  }
  const auto cpu_start = thread_cpu_ns();
  const auto cycles_start = thread_cycles();
  probe_sample sample{.index = ++state.scene_updates, .sent_ns = now_ns()};
  const auto result = advance_scene(app, state);
  sample.received_ns = now_ns();
  const auto cycles_end = thread_cycles();
  const auto cpu_end = thread_cpu_ns();
  if (cpu_start >= 0 && cpu_end >= cpu_start) {
    sample.cpu_ns = cpu_end - cpu_start;
  }
  if (cycles_start >= 0 && cycles_end >= cycles_start) {
    sample.cpu_cycles = cycles_end - cycles_start;
  }
  state.scene_trace.record(sample);
  return result;
}

gneiss::error native_update(gneiss::app::application& app, response_context& state) try {
  if (state.stall && state.sent.load() == 1U && state.keys.load() == 0U) {
    std::this_thread::sleep_for(50ms);
    state.stall = false;
  }
  gneiss::input::event event;
  while (gneiss::error{app.input().poll(event)} == gneiss::error::success) {
    if (event.type == gneiss::input::event_type::key &&
        event.data.key.physical_key == 4U /* USB HID A */ &&
        event.data.key.action == gneiss::input::key_action::pressed) {
      const probe_sample sample{
          .index = state.keys.load() + 1U,
          .sent_ns = state.key_sent.load(),
          .received_ns = now_ns(),
      };
      state.key_ms.push_back(static_cast<double>(sample.duration()) / 1e6);
      if (state.trace) {
        state.key_trace.record(sample);
      }
      std::scoped_lock lock(state.mutex);
      ++state.keys;
      state.received.notify_all();
    }
  }
  std::vector<gneiss::tasks::completion> results;
  state.scheduler.poll(state.scope, results);
  for (const auto& result : results) {
    if (result.outcome.state != gneiss::tasks::state::succeeded) {
      state.failed = true;
    }
    const probe_sample sample{
        .index = state.tasks.load() + 1U,
        .sent_ns = state.task_finished.load(),
        .received_ns = now_ns(),
    };
    state.task_ms.push_back(static_cast<double>(sample.duration()) / 1e6);
    if (state.trace) {
      state.task_trace.record(sample);
    }
    std::scoped_lock lock(state.mutex);
    ++state.tasks;
    state.received.notify_all();
  }
  const auto scene_result = advance_scene_observed(app, state);
  if (scene_result != gneiss::error::success) {
    return scene_result;
  }
  if (state.failed || clock_type::now() > state.deadline) {
    state.failed = true;
    app.request_exit();
    return gneiss::error::success;
  }
  return gneiss::error::success;
} catch (...) {
  return gneiss::error::internal;
}
bool close_requested(response_context& state) {
  state.close_ms = static_cast<double>(now_ns() - state.close_sent.load()) / 1e6;
  return true;
}
double percentile(std::vector<double> values, double fraction) {
  std::ranges::sort(values);
  return values.empty()
             ? 0.0
             : values[static_cast<std::size_t>(fraction * static_cast<double>(values.size() - 1U))];
}
// 单个未确认样本避免覆盖时间戳；独立发送线程能够观测主循环停顿。
void send_probes(response_context& state, HWND window) noexcept {
  try {
    for (unsigned index = 1U; (index <= 64U || !state.scene_ready) && !state.stopped; ++index) {
      std::this_thread::sleep_for(20ms);
      state.key_sent = now_ns();
      state.sent = index;
      gneiss::tasks::handle task;
      const auto submitted = state.scheduler.submit(
          {.name = "response", .scope = state.scope},
          [&](const gneiss::tasks::context&) {
            state.task_finished = now_ns();
            return gneiss::tasks::outcome{};
          },
          task);
      if (submitted != gneiss::tasks::submit_result::success ||
          PostMessageW(window, WM_KEYDOWN, 'A', 0x001e0001) == 0 ||
          PostMessageW(window, WM_KEYUP, 'A', static_cast<LPARAM>(0xc01e0001U)) == 0) {
        state.failed = true;
        break;
      }
      std::unique_lock lock(state.mutex);
      if (!state.received.wait_for(lock, 2s, [&] {
            return state.stopped || (state.keys >= index && state.tasks >= index);
          })) {
        state.probe_timed_out = true;
        state.timed_out_probe_ms = static_cast<double>(now_ns() - state.key_sent.load()) / 1e6;
        state.failed = true;
        break;
      }
    }
  } catch (...) {
    state.failed = true;
  }
  state.close_sent = now_ns();
  if (PostMessageW(window, WM_CLOSE, 0U, 0) == 0) {
    state.failed = true;
  }
}
bool write_probe_trace(const response_context& state, const char* path) {
  if (!state.trace) {
    return true;
  }
  std::ofstream output(std::string(path) + ".probes.csv");
  output << "kind,index,sent_ns,received_ns,latency_ms,cpu_ns,cpu_cycles\n";
  state.key_trace.write(output, "key");
  state.task_trace.write(output, "task");
  state.scene_trace.write(output, "scene");
  return static_cast<bool>(output);
}

} // namespace

int main(int argc, char** argv) try {
  response_context state;
  bool inject_stall = false;
  std::string asset_root;
  for (int index = 2; index < argc; ++index) {
    const std::string_view argument(argv[index]);
    if (argument == "stall") {
      inject_stall = true;
    } else if (argument == "--trace") {
      state.trace = true;
    } else if (argument == "--assets" && index + 1 < argc && asset_root.empty()) {
      asset_root = argv[++index];
    } else {
      return 2;
    }
  }
  if (!asset_root.empty()) {
    state.deadline = clock_type::now() + 15min;
    state.scene_ready = false;
  }
  state.stall = inject_stall;
  state.key_ms.reserve(asset_root.empty() ? 64U : 45000U);
  state.task_ms.reserve(asset_root.empty() ? 64U : 45000U);
  const auto title = "Gneiss Response " + std::to_string(GetCurrentProcessId());
  std::shared_ptr<gneiss::app::application> app;
  gneiss::app::configuration desc;
  desc.enable_window = true;
  desc.asset_root = asset_root;
  desc.executor = &state.scheduler;
  desc.window.visible = false;
  desc.window.high_dpi = false;
  desc.window.title = title;
  desc.window.width = 320U;
  desc.window.height = 240U;
  if (gneiss::test_support::assign_value(
          gneiss::app::application::create(desc, gneiss::test_support::make_engine_registry()), app)
          .failed()) {
    return 1;
  }
  app->add_system(gneiss::app::stage::events, "window.close",
                  [&](const gneiss::app::event_context& events) {
                    if (events.close_requested() && close_requested(state))
                      app->request_exit();
                  });
  app->add_system(gneiss::app::stage::update, "response.update",
                  [&](const auto&) { return native_update(*app, state); });
  auto world = gneiss::create_native(app->registry());
  if (!world)
    return 1;
  state.world = world->get();
  auto binding = gneiss::world_render_binding::create(**world, app->render());
  if (!binding)
    return 1;
  example::scope_exit stop{[&] {
    app->request_exit();
    (void)app->run();
  }};
  app->on_stop("response.scene", [&] {
    state.scene_request = {};
    state.visuals.reset();
    binding->reset();
    world->reset();
  });
  gneiss::test_support::add_scene_render_systems(*app, **world, **binding);
  if (!app->step())
    return 1;
  if (!asset_root.empty() &&
      gneiss::test_support::take_value(
          app->assets().load<gneiss::scene>("asset://scenes/scene.scene.json"),
          state.scene_request) != gneiss::error::success) {
    return 1;
  }
  auto* const window = FindWindowA(nullptr, title.c_str());
  if (window == nullptr) {
    return 2;
  }
  std::jthread sender([&] { send_probes(state, window); });
  const auto result = app->run();
  {
    std::scoped_lock lock(state.mutex);
    state.stopped = true;
    state.received.notify_all();
  }
  sender.join();
  const double key_max = percentile(state.key_ms, 1.0);
  const double task_max = percentile(state.task_ms, 1.0);
  const bool passed =
      result.ok() && !state.failed && state.keys >= 64U && state.tasks == state.keys &&
      state.scene_ready && state.close_ms > 0.0 &&
      (inject_stall
           ? key_max >= 40.0
           : key_max <= 100.0 && task_max <= 100.0 && state.close_ms <= 100.0 &&
                 percentile(state.key_ms, 0.95) <= 33.3 && percentile(state.task_ms, 0.95) <= 33.3);
  if (argc > 1) {
    if (!write_probe_trace(state, argv[1])) {
      return 4;
    }
    std::ofstream output(argv[1]);
    output << "{\"passed\":" << std::boolalpha << passed << ",\"keys\":" << state.keys.load()
           << ",\"tasks\":" << state.tasks.load()
           << ",\"key_p95_ms\":" << percentile(state.key_ms, 0.95) << ",\"key_max_ms\":" << key_max
           << ",\"task_p95_ms\":" << percentile(state.task_ms, 0.95)
           << ",\"task_max_ms\":" << task_max << ",\"close_ms\":" << state.close_ms
           << ",\"nodes\":" << state.nodes << ",\"resources\":" << state.resources
           << ",\"loaded_scene\":" << !asset_root.empty() << ",\"injected_stall\":" << inject_stall
           << ",\"scene_ready\":" << state.scene_ready.load()
           << ",\"probe_timed_out\":" << state.probe_timed_out
           << ",\"timed_out_probe_ms\":" << state.timed_out_probe_ms << "}\n";
    if (!output) {
      return 4;
    }
  }
  std::printf("输入=%u，任务=%u，输入最大=%.3f ms，任务最大=%.3f ms，关闭=%.3f ms\n",
              state.keys.load(), state.tasks.load(), key_max, task_max, state.close_ms);
  return passed ? 0 : 3;
} catch (...) {
  return 5;
}
