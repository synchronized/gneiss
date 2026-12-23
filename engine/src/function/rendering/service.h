// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "lighting.h"
#include "material_binding.h"
#include <array>
#include <gneiss/function/world/world_runtime.h>
#include <granit/standard/forward/forward.h>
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
  // 同设备上的请求共享准备中或已就绪的资源。设备需比请求和发布结果长寿。
  granit::rendering::material_result<material_request>
  prepare_material(const material_input& input);
  // 释放缓存持有的引用，已开始的请求和已发布的绑定继续有效。
  void clear_material_cache();
  // 在设备线程准备光照组。调用方保活三张输入纹理直到最后一次绘制提交。
  granit::rendering::material_result<lighting_request>
  prepare_lighting(const granit::gpu::shader_program& program, granit::gpu::texture_ref layers,
                   granit::gpu::texture_ref environment, granit::gpu::texture_ref shadow);
  struct resource_counts {
    std::uint64_t textures{}, samplers{};
  };
  resource_counts material_allocations() const { return allocations_; }
  bool attach(world_runtime& world);
  bool detach(world_runtime& world);
  // 在设备线程按世界基线提交变更。失败不推进序号，创建结果按输入顺序返回。
  std::optional<granit::rendering::sync_point> applied(world_runtime& world) const;
  granit::rendering::scene_result<caors::vector<granit::rendering::object_id>>
  apply(world_runtime& world, granit::rendering::sync_point next,
        std::span<const granit::rendering::change> changes);

  struct observation {
    std::uint64_t id;
    granit::gpu::pixel_extent extent;
    granit::rendering::camera camera;
    granit::rendering::directional_light sun;
    granit::rendering::shadow_settings shadows;
    granit::rendering::manual_exposure exposure;
  };
  // 同一世界的非零视图编号独占阴影缓存。换配置前释放视图。只在开始时读取当前快照。
  granit::rendering::material_result<void>
  begin_forward(world_runtime& world, const observation& input,
                const granit::rendering::forward_renderer& renderer);
  // 空表示等待。配方由调用方追加输出并提交。释放视图或解绑世界会撤销未取出的结果。
  std::optional<granit::rendering::material_result<granit::rendering::forward_recipe>>
  take_forward(world_runtime& world, std::uint64_t id);
  bool release_view(world_runtime& world, std::uint64_t id);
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
  std::vector<std::shared_ptr<material_request::image_entry>> images_;
  std::map<granit::gpu::filter_mode, std::shared_ptr<material_request::sampler_entry>> samplers_;
  resource_counts allocations_;
  struct world_scene {
    granit::rendering::scene scene;
    std::map<std::uint64_t, granit::rendering::forward_view_state> views;
  };
  std::map<world_runtime*, world_scene> scenes_;
  std::uint64_t epoch_{};
  std::optional<granit::gpu::capture_id> active_;
  std::array<std::optional<association>, 64> pending_{};
  std::size_t cursor_{}, unmatched_{};
};
}
