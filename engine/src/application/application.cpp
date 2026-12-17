// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <caors/execution/thread_pool.h>
#include <caors/platform/detection.h>
#include <caors/profiling/profiling.h>
#include <cmath>
#include <gneiss/application/application.h>
#include <gneiss/function/ecs/scheduler.h>
#include <utility>

namespace gneiss {
#if GNEISS_HAS_OFFLINE_AUDIO
audio_context* application::audio(std::uint32_t rate) {
  if (!project() || rate < 8000 || rate > 192000)
    return nullptr;
  if (!audio_)
    audio_.reset(
        new audio_context(project_->assets(), project_->project_, project_->game_,
                          audio_context::membership{[host = project()](const world_runtime& world) {
                            return host->owns(world);
                          }},
                          rate));
  return audio_->rate_ == rate ? audio_.get() : nullptr;
}
#endif
bool register_scene_components(caors::meta::registry_builder&);
namespace {
// 接纳发生在 Game 域。切换失败时在原域交付拒绝，不把它报告为解码失败。
caors::task<void> decode_on(caors::executor_ref data, generation_ptr generation, std::string json,
                            caors::completion_source<scene_load> result,
                            std::optional<vfs::open_task> opening = {}, std::size_t limit = 0,
                            scene_format format = scene_format::json) {
  io::bytes backing;
  if (opening) {
    auto file = co_await std::move(*opening);
    if (!file) {
      (void)result.try_set_value(scene_load{scene_load::status::read_failed, {}, file.error()});
      co_return;
    }
    auto bytes = co_await file->read_all_async(limit);
    if (!bytes) {
      (void)result.try_set_value(scene_load{scene_load::status::read_failed, {}, bytes.error()});
      co_return;
    }
    backing = std::move(*bytes);
  }
  if (!(co_await caors::schedule_on{data})) {
    (void)result.try_set_value(scene_load{scene_load::status::rejected, {}});
    co_return;
  }
  auto token = co_await caors::this_coro::cancellation_token{};
  if (token.stop_requested()) {
    (void)result.try_set_cancelled();
    co_return;
  }
  auto view = backing.view();
  std::string_view text = json;
  if (!view.empty())
    text = {reinterpret_cast<const char*>(view.data()), view.size()};
  auto record = format == scene_format::messagepack ? read_scene(*generation, view)
                                                    : read_scene(*generation, text);
  (void)result.try_set_value(scene_load{
      record ? scene_load::status::loaded : scene_load::status::invalid_data, std::move(record)});
}
} // namespace

project_host::project_host(construction_key, caors::scope& root, caors::executor_ref game,
                           caors::executor_ref data, generation_ptr generation)
    : generation_(std::move(generation)), game_(game), data_(data), project_(root.make_child()),
      assets_(project_.make_child()), manager_(generation_, files_, assets_, game_, data_) {}

bool project_host::owns(const world_runtime& target) const noexcept {
  return !stopping_ && std::ranges::any_of(worlds_, [&](auto& world) { return &world == &target; });
}
world_runtime* project_host::create_world(simulation_config config) {
  if (stopping_ || !config.valid() || project_.get_stop_token().stop_requested())
    return nullptr;
  auto& world = worlds_.emplace_back(project_, game_, config);
  if (workers_ && !world.entities().use_workers(workers_)) {
    world.request_stop();
    worlds_.pop_back();
    return nullptr;
  }
  return &world;
}

caors::result<shared_scene, caors::submit_error> project_host::load_scene(std::string json) {
  auto pair = caors::make_completion<scene_load>(assets_);
  if (!pair)
    return caors::unexpected{pair.error()};
  auto job =
      assets_.spawn(decode_on(data_, generation_, std::move(json), std::move(pair->first)), game_);
  if (!job)
    return caors::unexpected{job.error()};
  return std::move(pair->second);
}

caors::result<shared_scene, caors::submit_error>
project_host::load_scene_file(std::string_view path, std::size_t max_bytes, scene_format format) {
  auto pair = caors::make_completion<scene_load>(assets_);
  if (!pair)
    return caors::unexpected{pair.error()};
  auto job = assets_.spawn(decode_on(data_, generation_, {}, std::move(pair->first),
                                     files_.open(path), max_bytes, format),
                           game_);
  if (!job)
    return caors::unexpected{job.error()};
  return std::move(pair->second);
}

void project_host::stop() noexcept {
  // 来源析构和取消回调可同步重入。先关闭整个项目树的接纳。
  stopping_ = true;
  project_.close();
  manager_.close();
  files_.close();
  for (auto& world : worlds_)
    world.request_stop();
  project_.request_cancel();
}

std::size_t project_host::prepare_frame() noexcept {
  // Game 回调和系统都能新增 World 或等待，统一在帧入口划定范围。
  for (auto& world : worlds_)
    world.prepare_host_frame();
  return worlds_.size();
}

bool project_host::advance(simulation_clock::seconds delta, std::size_t remaining) {
  bool ok = true;
  for (auto& world : worlds_) {
    if (!remaining)
      break;
    --remaining;
    if (!world.stopping() && !world.advance_host_frame(delta))
      ok = false;
  }
  return ok;
}

application::application(std::size_t capacity, std::size_t data_capacity)
    : application(application_options{capacity, data_capacity}) {}

application::application(application_options options)
    : options_(options), game_(std::max<std::size_t>(1, options.game_capacity)) {}

start_result application::start(register_project extend, std::stop_token stop) {
  if (phase_ != application_phase::idle)
    return start_result::invalid_state;
  phase_ = application_phase::starting;
  // 正常失败、注册回调抛出或项目构造失败均走同一关闭路径。
  struct rollback {
    application& host;
    ~rollback() {
      if (host.phase() != application_phase::ready) {
        host.request_stop();
        host.poll();
      }
    }
  } guard{*this};
  if (!options_.game_capacity || !options_.data_capacity || options_.background_threads == 1 ||
      (options_.background_threads && (CAORS_PLATFORM_WEB || !caors::thread_pool::supported())))
    return start_result::invalid_config;
  if (stop.stop_requested())
    return start_result::cancelled;
  auto candidate = build_generation(extend, register_scene_components);
  if (!candidate)
    return start_result::registration_failed;
  if (stop.stop_requested() || phase_ != application_phase::starting)
    return start_result::cancelled;
  const auto capacity = options_.data_capacity;
  if (options_.background_threads) {
    workers_ = std::make_shared<ecs::workers>(options_.background_threads);
    // 后台解码串行执行，普通任务和 schedule_on 续体各自有界。为帧作业留出线程。
    data_lane_ = workers_->create_lane({capacity, capacity, 1});
    if (!data_lane_)
      return start_result::invalid_config;
  } else {
    data_.emplace(capacity, capacity);
  }
  auto data = data_lane_ ? caors::executor_ref{*data_lane_} : caors::executor_ref{*data_};
  project_.emplace(project_host::construction_key{}, runtime_.root_scope(),
                   caors::executor_ref{game_}, data, std::move(candidate));
  project_->workers_ = workers_;
  if (stop.stop_requested())
    return start_result::cancelled;
  phase_ = application_phase::ready;
  return start_result::ready;
}

project_host* application::project() noexcept {
  return phase_ == application_phase::ready ? &*project_ : nullptr;
}

bool application::tick(simulation_clock::seconds delta) {
  if (phase_ != application_phase::ready || polling_ || !std::isfinite(delta.count()) ||
      delta.count() < 0)
    return false;
  // 一个有效宿主帧只有此处标记，固定步、额外轮询和关闭排空都不补帧。
  CAORS_PROFILE_FRAME_MARK();
  CAORS_PROFILE_SCOPE("runtime.update");
  // EX05：先交付已排队的 Game 工作。回调可能已发起停止或完成排空。
  const auto worlds = project_->prepare_frame();
  poll();
  if (phase_ != application_phase::ready)
    return false;
  polling_ = true;
  bool ok = project_->advance(delta, worlds);
  polling_ = false;
  if (phase_ == application_phase::stopping)
    poll();
  return ok;
}

#if GNEISS_HAS_NATIVE_IO
vfs::mount_source application::directory(std::filesystem::path root, std::size_t max_bytes) {
  if (phase_ != application_phase::ready)
    return {};
  if (!native_)
    native_.emplace(storage_);
  return vfs::directory(*native_, std::move(root), max_bytes);
}
#endif

void application::request_stop() noexcept {
  if (phase_ == application_phase::stopping || phase_ == application_phase::stopped)
    return;
  phase_ = application_phase::stopping;
  CAORS_PROFILE_SCOPE("runtime.stop");
  // 停止期间的重入 poll 不能提前销毁正在执行 stop 的项目。
  const bool previous = std::exchange(polling_, true);
#if GNEISS_HAS_OFFLINE_AUDIO
  if (audio_)
    audio_->close();
#endif
  storage_.close();
  if (project_)
    project_->stop();
#if GNEISS_HAS_NATIVE_IO
  if (native_)
    native_->close();
#endif
  runtime_.close();
  runtime_.request_cancel();
  polling_ = previous;
}

void application::poll() {
  if (polling_ || phase_ == application_phase::stopped)
    return;
  CAORS_PROFILE_SCOPE("runtime.poll");
  polling_ = true;
  if (data_)
    data_->poll_n(options_.data_capacity);
  game_.poll_n(options_.game_capacity);
#if GNEISS_HAS_OFFLINE_AUDIO
  if (audio_ && phase_ == application_phase::ready)
    audio_->poll();
#endif
  bool drained = runtime_.drained();
#if GNEISS_HAS_NATIVE_IO
  if (native_ && !native_->stopped())
    drained = false;
#endif
  // 手动事务和组件访问回调可以重入停止与轮询。任务域排空时仍可能有同步借用。
  if (phase_ == application_phase::stopping && drained &&
      (!project_ || std::ranges::all_of(project_->worlds_, &world_runtime::stopped))) {
#if GNEISS_HAS_OFFLINE_AUDIO
    audio_.reset();
#endif
    project_.reset();
    if (data_)
      data_->close();
    if (data_lane_)
      data_lane_->close();
    game_.close();
    if (game_.state() == caors::executor_state::stopped &&
        (!data_ || data_->state() == caors::executor_state::stopped) &&
        (!data_lane_ || data_lane_->state() == caors::executor_state::stopped)) {
      data_lane_ = nullptr;
      workers_.reset();
      phase_ = application_phase::stopped;
    }
  }
  polling_ = false;
}
} // namespace gneiss
