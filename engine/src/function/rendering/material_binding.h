// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/resource/media/residency.h>
#include <granit/rendering/material.h>

namespace gneiss::rendering {
// 控制域按固定版本读取，跨线程只交付自持有的快照和字节。
struct material_input {
  asset::material_residency surface;
  std::size_t pass;
  granit::gpu::shader_program program;
  std::map<caors::guid, asset::chunk> pixels;
};
caors::task<asset::result<material_input>>
read_material(asset::manager& assets, asset::material_residency surface, std::size_t pass);

// 同一绘制项的固定状态与绑定共同发布。附件的清除和保留策略由绘制顺序决定。
struct published_material {
  granit::rendering::material binding;
  granit::gpu::depth_state depth;
  granit::gpu::blend_mode blend;
  granit::gpu::raster_state raster;
  void configure(granit::gpu::graphics_pipeline_desc& pipeline) const {
    pipeline.depth = depth;
    pipeline.blend = blend;
    pipeline.raster = raster;
  }
};
// 设备线程独占。设备必须比请求长寿，丢弃请求取消观察。只发布完整的绑定。
class material_request {
public:
  // 空表示等待设备推进。成功或失败均为终态，重复取回返回 stale。
  std::optional<granit::rendering::material_result<published_material>> poll();

private:
  friend class service;
  struct image_entry;
  struct sampler_entry;
  explicit material_request(granit::gpu::device& device,
                            granit::rendering::material_template definition)
      : device_(device), instance_(std::move(definition)) {}
  granit::gpu::device& device_;
  granit::rendering::material_instance instance_;
  std::optional<granit::rendering::prepared_material> pending_;
  std::map<caors::guid, std::shared_ptr<image_entry>> images_;
  std::map<caors::guid, std::shared_ptr<sampler_entry>> samplers_;
  material_state state_;
  bool finished_{};
};
}
