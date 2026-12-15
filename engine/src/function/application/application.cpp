// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/application/application.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace gneiss {
namespace {
// 接纳发生在 Game 域。切换失败时在原域交付拒绝，不把它报告为解码失败。
caors::task<void> decode_on(caors::executor_ref data, generation_ptr generation, std::string json,
                            caors::completion_source<scene_load> result,
                            std::optional<vfs::open_task> opening = {}, std::size_t limit = 0) {
  io::bytes backing;
  if (opening) {
    auto file = co_await std::move(*opening);
    if (!file) {
      (void)result.try_set_value(scene_load{scene_load::status::read_failed, {}});
      co_return;
    }
    auto bytes = co_await file->read_all_async(limit);
    if (!bytes) {
      (void)result.try_set_value(scene_load{scene_load::status::read_failed, {}});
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
  auto record = read_scene(*generation, text);
  (void)result.try_set_value(scene_load{
      record ? scene_load::status::loaded : scene_load::status::invalid_data, std::move(record)});
}
} // namespace

project_host::project_host(construction_key, caors::scope& root, caors::executor_ref game,
                           caors::executor_ref data, generation_ptr generation)
    : generation_(std::move(generation)), game_(game), data_(data), project_(root.make_child()),
      assets_(project_.make_child()) {}

world_runtime* project_host::create_world() {
  if (project_.get_stop_token().stop_requested())
    return nullptr;
  return &worlds_.emplace_back(project_, game_);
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
project_host::load_scene_file(std::string_view path, std::size_t max_bytes) {
  auto pair = caors::make_completion<scene_load>(assets_);
  if (!pair)
    return caors::unexpected{pair.error()};
  auto job = assets_.spawn(
      decode_on(data_, generation_, {}, std::move(pair->first), files_.open(path), max_bytes),
      game_);
  if (!job)
    return caors::unexpected{job.error()};
  return std::move(pair->second);
}

void project_host::stop() noexcept {
  files_.close();
  project_.close();
  for (auto& world : worlds_)
    world.request_stop();
  project_.request_cancel();
}

void project_host::advance(simulation_clock::seconds delta) {
  for (auto& world : worlds_) {
    if (!world.stopping())
      (void)world.advance(delta);
  }
}

application::application(std::size_t capacity, std::size_t data_capacity)
    : capacity_(data_capacity ? capacity : 0), game_(std::max<std::size_t>(1, capacity)),
      // schedule_on 使用续体席位，普通队列容量不会限制并发解码数。
      data_(std::max<std::size_t>(1, data_capacity), std::max<std::size_t>(1, data_capacity)) {}

start_result application::start(register_project extend, std::stop_token stop) {
  if (phase_ != application_phase::idle)
    return start_result::invalid_state;
  phase_ = application_phase::starting;
  auto fail = [this](start_result error) {
    request_stop();
    poll();
    return error;
  };
  if (!capacity_)
    return fail(start_result::invalid_config);
  if (stop.stop_requested())
    return fail(start_result::cancelled);
  auto candidate = build_generation(extend);
  if (!candidate)
    return fail(start_result::registration_failed);
  if (stop.stop_requested() || phase_ != application_phase::starting)
    return fail(start_result::cancelled);
  project_.emplace(project_host::construction_key{}, runtime_.root_scope(),
                   caors::executor_ref{game_}, caors::executor_ref{data_}, std::move(candidate));
  if (stop.stop_requested())
    return fail(start_result::cancelled);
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
  project_->advance(delta);
  poll();
  return true;
}

#ifdef GNEISS_NATIVE_IO
vfs::mount_source application::directory(std::filesystem::path root, std::size_t max_bytes) {
  if (phase_ != application_phase::ready)
    return {};
  if (!native_)
    native_.emplace(storage_);
  return native_->directory(std::move(root), max_bytes);
}
#endif

void application::request_stop() noexcept {
  if (phase_ == application_phase::stopping || phase_ == application_phase::stopped)
    return;
  phase_ = application_phase::stopping;
  if (project_)
    project_->stop();
  storage_.close();
#ifdef GNEISS_NATIVE_IO
  if (native_)
    native_->close();
#endif
  runtime_.close();
  runtime_.request_cancel();
}

void application::poll() {
  if (polling_ || phase_ == application_phase::stopped)
    return;
  polling_ = true;
  // 两个逻辑域由同一线程分轮驱动，不阻塞等待下一次宿主帧。
  data_.poll_n(capacity_);
  game_.poll_n(capacity_);
  bool drained = runtime_.drained();
#ifdef GNEISS_NATIVE_IO
  if (native_ && !native_->stopped())
    drained = false;
#endif
  if (phase_ == application_phase::stopping && drained) {
    project_.reset();
    data_.close();
    game_.close();
    if (game_.state() == caors::executor_state::stopped &&
        data_.state() == caors::executor_state::stopped)
      phase_ = application_phase::stopped;
  }
  polling_ = false;
}
} // namespace gneiss
