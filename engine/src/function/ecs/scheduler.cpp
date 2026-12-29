// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/execution/current.h>
#include <caors/execution/thread_pool.h>
#include <caors/jobs/scheduler.h>
#include <caors/platform/detection.h>
#include <caors/profiling/profiling.h>
#include <gneiss/function/ecs/scheduler.h>

namespace gneiss::ecs {
struct workers::impl {
  caors::thread_pool pool;
  caors::jobs::scheduler jobs;
  explicit impl(std::size_t count)
      : pool(caors::thread_pool_options{count, count}), jobs(caors::executor_ref{pool}, 1, count) {}
  ~impl() {
    // 图退休后执行器仍可能正在归还调度席位。先关闭接纳，保持调度器存活到最后一轮退出。
    jobs.close();
    (void)pool.join();
  }
  bool execute(const caors::jobs::job_graph& graph, std::stop_token stop) {
#if CAORS_PLATFORM_WEB
    (void)graph;
    (void)stop;
    return false;
#else
    using status = caors::jobs::job_status;
    auto retired = std::make_shared<std::atomic<status>>(status::pending);
    caors::jobs::job_lifetime lifetime;
    lifetime.cancellation = stop;
    lifetime.on_retired = decltype(lifetime.on_retired){[retired](status value) noexcept {
      retired->store(value);
      retired->notify_one();
    }};
    auto run = jobs.submit_tracked(graph, std::move(lifetime));
    if (!run)
      return false;
    // 接纳后必须保活分片和输出，直到实际退休。只从原生宿主协调线程等待。
    retired->wait(status::pending);
    return retired->load() == status::succeeded;
#endif
  }
};
workers::workers(std::size_t count) {
  if (count && caors::thread_pool::supported() && !CAORS_PLATFORM_WEB)
    pool_ = std::make_unique<impl>(count);
}
workers::~workers() = default;
bool workers::enabled() const { return bool(pool_); }
caors::executor_lane* workers::create_lane(caors::executor_lane_options options) {
  if (!pool_)
    return nullptr;
  auto lane = pool_->pool.create_lane(options);
  return lane ? *lane : nullptr;
}
namespace {
bool conflict(const detail::access& a, const detail::access& b) {
  if (a.exclusive || b.exclusive)
    return true;
  for (auto& [key, write] : a.keys) {
    if (key.first == detail::domain::event)
      continue; // 只读上一批，写入当前 Job 私有批。
    if (key.first == detail::domain::service) {
      for (auto& item : b.keys)
        if (item.first.first == key.first)
          return true;
    }
    auto it = b.keys.find(key);
    if (it != b.keys.end() && (write || it->second))
      return true;
  }
  return false;
}
}
bool scheduler::compile() {
  if (!changed_)
    return true;
  plan_.clear();
  std::map<std::type_index, std::size_t> index;
  for (std::size_t i = 0; i < systems_.size(); ++i) {
    index.emplace(systems_[i].type, i);
    for (auto& item : systems_[i].permissions.keys) {
      auto& key = item.first;
      if ((key.first == detail::domain::resource || key.first == detail::domain::service) &&
          !objects_.contains(key))
        return fail(failure::missing_binding);
    }
  }
  std::vector<std::vector<std::size_t>> prev(systems_.size());
  for (auto& [from, to] : edges_) {
    if (!index.contains(from) || !index.contains(to))
      return fail(failure::dependency);
    prev[index.at(to)].push_back(index.at(from));
  }
  std::vector<bool> placed(systems_.size());
  for (auto stage : {phase::fixed, phase::update}) {
    for (;;) {
      std::size_t i = 0;
      for (; i < systems_.size(); ++i)
        if (!placed[i] && systems_[i].config.stage == stage &&
            std::ranges::all_of(prev[i], [&](auto n) { return bool(placed[n]); }))
          break;
      if (i == systems_.size())
        break;
      auto& current = systems_[i];
      // 只合并拓扑序中连续且互不依赖的 Worker。Game 单独占用一段。
      if (plan_.empty() || plan_.back().stage != stage || current.config.thread == affinity::game ||
          std::ranges::any_of(plan_.back().indices, [&](auto n) {
            return systems_[n].config.thread == affinity::game ||
                   std::ranges::find(prev[i], n) != prev[i].end() ||
                   conflict(current.permissions, systems_[n].permissions);
          }))
        plan_.push_back({stage, {}});
      plan_.back().indices.push_back(i);
      placed[i] = true;
    }
    for (std::size_t i = 0; i < systems_.size(); ++i)
      if (!placed[i] && systems_[i].config.stage == stage)
        return fail(failure::dependency);
  }
  changed_ = false;
  return true;
}
bool scheduler::execute(frame_time time) {
  std::vector<std::unique_ptr<detail::output>> outputs;
  auto& previous = messages_[time.stage];
  detail::mailbox next;
  {
    guard lock(running_);
    CAORS_PROFILE_SCOPE("ecs.schedule");
    for (auto& group : plan_) {
      if (group.stage != time.stage)
        continue;
      if (stop_.stop_requested())
        return fail(failure::stopped);
      std::vector<std::vector<entt::entity>> matches;
      caors::jobs::job_graph_builder graph;
      auto start = outputs.size();
      bool parallel = workers_ && workers_->enabled() && !caors::current_executor() &&
                      systems_[group.indices.front()].config.thread == affinity::worker;
      for (auto i : group.indices) {
        auto& s = systems_[i];
        auto grain = s.config.grain;
        auto enqueue = [&](std::span<const entt::entity> slice) {
          auto& result = *outputs.emplace_back(std::make_unique<detail::output>());
          auto invoke = [&, slice]() noexcept {
            if (stop_.stop_requested())
              return;
#if CAORS_HAS_EXCEPTIONS
            try {
#endif
              detail::invocation call{*this, objects_, previous,           result,
                                      time,  slice,    s.config.grain != 0};
              CAORS_PROFILE_DETAIL_SCOPE("ecs.update");
              result.success = s.update(call) && call.lifetime->good;
#if CAORS_HAS_EXCEPTIONS
            } catch (...) {
              result.success = false;
            }
#endif
          };
          if (parallel)
            graph.add([invoke](caors::jobs::job_context&) noexcept { invoke(); });
          else
            invoke();
        };
        if (!grain)
          enqueue({});
        else {
          std::span<const entt::entity> remaining = matches.emplace_back(s.match(*this));
          while (!remaining.empty()) {
            auto size = std::min(grain, remaining.size());
            enqueue(remaining.first(size));
            remaining = remaining.subspan(size);
          }
        }
      }
      if (parallel && outputs.size() != start) {
        auto built = std::move(graph).build();
        if (!built)
          return fail(failure::submission);
        if (!workers_->pool_->execute(*built, stop_))
          return fail(stop_.stop_requested() ? failure::stopped : failure::submission);
      }
      if (stop_.stop_requested())
        return fail(failure::stopped);
      for (auto j = start; j < outputs.size(); ++j)
        if (!outputs[j]->success)
          return fail(failure::system);
    }
    for (auto& result : outputs)
      detail::merge(next, result->sent);
  }
  auto& committed = time.stage == phase::fixed ? fixed_events_ : update_events_;
  guard playback(playing_);
  CAORS_PROFILE_SCOPE("ecs.commit");
  endpoint::queues external;
  requests_.drain(external, false);
  for (auto& result : outputs)
    for (const auto& record : result->writes)
      notify(record);
  for (auto& result : outputs)
    result->commands.flush(*this, stop_, committed);
  for (auto& buffer : external.commands)
    buffer.flush(*this, stop_, committed);
  if (stop_.stop_requested())
    return fail(failure::stopped);
  if (!propagate())
    return fail(failure::transform);
  for (auto& item : committed)
    detail::merge(next, item.payload);
  if (time.stage == phase::update) {
    endpoint::queues delivery;
    requests_.drain(delivery, true);
    for (auto& batch : delivery.events)
      detail::merge(next, batch);
  }
  if (stop_.stop_requested())
    return fail(failure::stopped);
  previous.swap(next);
  committed.clear();
  return true;
}
bool scheduler::run(std::uint64_t tick, std::uint32_t steps, double fixed, double delta) noexcept {
#if CAORS_HAS_EXCEPTIONS
  try {
#endif
    if (error_ != failure::none)
      return false;
    if (!ready())
      return fail(failure::stopped);
    if (!compile())
      return false;
    for (std::uint32_t i = 0; i < steps; ++i) {
      CAORS_PROFILE_SCOPE("world.fixed_step");
      if (!execute({phase::fixed, ++tick, fixed}))
        return false;
    }
    return execute({phase::update, tick, delta});
#if CAORS_HAS_EXCEPTIONS
  } catch (...) {
    return fail(failure::system);
  }
#endif
}
storage::guard::~guard() {
  active = nullptr;
  if (deferred_close)
    deferred_close->close();
}
void scheduler::close() noexcept {
  endpoint::shutdown{requests_.state_}();
  if (closed_ || running_)
    return; // 正在运行的系统由 World 在 Run 退休后关闭。
  // 手动播放可能嵌套组件编辑。等整批提交或回滚完毕，再释放组件和服务。
  if (auto* boundary = playing_ ? playing_ : editing_) {
    boundary->deferred_close = this;
    return;
  }
  guard shutdown(editing_);
  close_storage();
  for (auto it = systems_.rbegin(); it != systems_.rend(); ++it)
    it->shutdown();
  systems_.clear();
  discard_events();
  messages_.clear();
  registry_.clear();
  objects_.clear();
}
}
