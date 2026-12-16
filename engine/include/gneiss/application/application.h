// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#ifndef GNEISS_HEADLESS_APPLICATION_HPP_
#define GNEISS_HEADLESS_APPLICATION_HPP_

#include <gneiss/config.h>
#if GNEISS_HAS_OFFLINE_AUDIO
#include <gneiss/function/audio/audio_context.h>
#endif
#include <gneiss/infrastructure/asset/manager.h>
#include <gneiss/infrastructure/vfs/vfs.h>
#include <gneiss/resource/scene/scene_record.h>
#if GNEISS_HAS_NATIVE_IO
#include <gneiss/infrastructure/vfs/directory.h>
#endif
#include <caors/execution/executor_lane.h>
#include <caors/execution/manual_executor.h>
#include <gneiss/application/status.h>
#include <gneiss/function/world/world_runtime.h>
#include <list>
#include <stop_token>
#include <string>

namespace gneiss {
namespace ecs {
class workers;
}
struct scene_load {
  enum class status { loaded, invalid_data, rejected, read_failed };
  status outcome;
  std::optional<decoded_scene> scene;
  std::optional<io::error> read_error{};
};
using shared_scene = caors::shared_operation<scene_load>;

// 项目持有注册代和 World，资产生产者的作用域独立于各 World。
class project_host final {

public:
  // 只有 Application 可以创建，防止无注册代或未受宿主管理的项目。
  class construction_key {
    friend class application;
    construction_key() = default;
  };
  project_host(construction_key, caors::scope& root, caors::executor_ref game,
               caors::executor_ref data, generation_ptr generation);
  [[nodiscard]] generation_ptr reflection() const { return generation_; }
  // 返回稳定借用，至宿主完成关闭为止。
  [[nodiscard]] bool owns(const world_runtime& target) const noexcept;
  [[nodiscard]] world_runtime* create_world(simulation_config config = {});
  // 输入随任务移交，同一返回值可供多个 World 等待。队列拒绝时没有在途任务。
  [[nodiscard]] caors::result<shared_scene, caors::submit_error> load_scene(std::string json);

  [[nodiscard]] asset::manager& assets() noexcept { return manager_; }
  [[nodiscard]] vfs::mounts& files() noexcept { return files_; }
  [[nodiscard]] caors::result<shared_scene, caors::submit_error>
  load_scene_file(std::string_view path, std::size_t max_bytes,
                  scene_format format = scene_format::json);

private:
  friend class application;
  void stop() noexcept;
  std::size_t prepare_frame() noexcept;
  bool advance(simulation_clock::seconds delta, std::size_t remaining);
  bool stopping_{};
  generation_ptr generation_;
  caors::executor_ref game_;
  caors::executor_ref data_;
  caors::scope project_;
  caors::scope assets_;
  std::shared_ptr<ecs::workers> workers_;
  std::list<world_runtime> worlds_;
  vfs::mounts files_;
  asset::manager manager_;
};

/// 原生后台模式需要至少两个线程。默认手动推进，Web 只接受手动模式。
struct application_options {
  std::size_t game_capacity = 64;
  std::size_t data_capacity = 64;
  std::size_t background_threads = 0;
};

// 全部入口由宿主线程串行调用。停止后继续 poll 到 stopped，再销毁宿主。
class application final {
public:
  explicit application(std::size_t capacity = 64, std::size_t data_capacity = 64);
  /// 启用后台模式时，解码回调必须能在后台执行，不能访问 Game 域对象。
  explicit application(application_options options);
  [[nodiscard]] start_result start(register_project extend = nullptr, std::stop_token stop = {});
  [[nodiscard]] application_phase phase() const noexcept { return phase_; }
#if GNEISS_HAS_OFFLINE_AUDIO
  // 首次调用固定输出采样率，返回值借用到宿主关闭。
  [[nodiscard]] audio_context* audio(std::uint32_t rate);
#endif
  [[nodiscard]] project_host* project() noexcept;
  // 仅 tick 产生新帧。poll 只推进本轮已排队的执行与清理。
  [[nodiscard]] bool tick(simulation_clock::seconds delta);
  void poll();
  void request_stop() noexcept;
  [[nodiscard]] io::runtime& storage() noexcept { return storage_; }
#if GNEISS_HAS_NATIVE_IO
  [[nodiscard]] bool native_close_failed() const noexcept {
    return native_ && native_->close_failed();
  }
  [[nodiscard]] vfs::mount_source directory(std::filesystem::path root, std::size_t max_bytes);
#endif

private:
  application_phase phase_{application_phase::idle};
  bool polling_{};
  application_options options_;
  caors::manual_executor game_;
  std::optional<caors::manual_executor> data_;
  std::shared_ptr<ecs::workers> workers_;
  caors::executor_lane* data_lane_{};
  caors::async_runtime runtime_;
  io::runtime storage_;
#if GNEISS_HAS_NATIVE_IO
  std::optional<io::native_loop> native_;
#endif
  std::optional<project_host> project_;
#if GNEISS_HAS_OFFLINE_AUDIO
  std::unique_ptr<audio_context> audio_;
#endif
};
} // namespace gneiss
#endif
