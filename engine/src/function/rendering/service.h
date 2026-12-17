// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <array>
#include <gneiss/function/world/world_runtime.h>
#include <granit/rendering/scene.h>
#include <map>
#include <optional>
#include <span>

namespace gneiss::rendering {
// 渲染宿主在设备协调线程独占服务。项目与设备必须晚于服务销毁。
class service final {
public:
  explicit service(granit::gpu::device& device) : device_(device) {}
  service(const service&) = delete;
  ~service();
  bool attach(world_runtime& world);
  bool detach(world_runtime& world);
  std::optional<granit::gpu::capture_id> start();
  bool stop(granit::gpu::capture_id capture);
  std::optional<granit::gpu::submission>
  clear(world_runtime& world, granit::gpu::texture_view_ref target, std::uint64_t frame);
  struct timing {
    granit::gpu::capture_id capture;
    std::uint64_t scene_epoch, frame;
    std::chrono::nanoseconds elapsed;
  };
  // 单轮最多消费一批，未匹配或无效的结果不补零。
  std::size_t collect(std::span<timing> output);
  std::size_t unmatched() const { return unmatched_; }

private:
  struct association {
    granit::gpu::capture_id capture;
    granit::gpu::completion_point point;
    std::uint64_t epoch, frame;
  };
  granit::gpu::device& device_;
  std::map<world_runtime*, granit::rendering::scene> scenes_;
  std::uint64_t epoch_{};
  std::optional<granit::gpu::capture_id> active_;
  std::array<std::optional<association>, 64> pending_{};
  std::size_t cursor_{}, unmatched_{};
};
}
