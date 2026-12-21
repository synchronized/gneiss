// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/resource/media/residency.h>
#include <granit/rendering/material.h>

namespace gneiss::rendering {
// 控制域按固定版本读取，跨线程只交付自持有的快照和字节。
struct material_input {
  asset::material_residency surface;
  granit::gpu::shader_program program;
  std::optional<asset::chunk> pixels;
};
caors::task<asset::result<material_input>> read_material(asset::manager& assets,
                                                         asset::material_residency surface);

// 设备线程独占。设备必须比请求长寿，丢弃请求取消观察。只发布完整的绑定。
class material_request {
public:
  static granit::rendering::material_result<material_request> begin(granit::gpu::device& device,
                                                                    const material_input& input);
  // 空表示等待设备推进。成功或失败均为终态，重复取回返回 stale。
  std::optional<granit::rendering::material_result<granit::rendering::material>> poll();

private:
  explicit material_request(granit::gpu::device& device,
                            granit::rendering::material_template definition)
      : device_(device), instance_(std::move(definition)) {}
  granit::gpu::device& device_;
  granit::rendering::material_instance instance_;
  std::optional<granit::rendering::prepared_material> pending_;
  caors::guid image_id_, sampler_id_;
  std::uint32_t width_{}, height_{};
  std::optional<asset::chunk> pixels_;
  granit::gpu::texture_request image_request_;
  granit::gpu::texture_view_request view_request_;
  granit::gpu::sampler_request sampler_request_;
  std::optional<granit::gpu::texture> image_;
  std::optional<granit::gpu::texture_view> view_;
  std::optional<granit::gpu::sampler> sampler_;
  bool finished_{};
};
}
