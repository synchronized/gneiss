// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <array>
#include <granit/rendering/material.h>

namespace gneiss::rendering {
// 设备线程独占。已发布的组拥有采样器、视图和布局。底层纹理由渲染宿主持有。
struct lighting_binding {
  std::array<granit::gpu::texture_view, 3> views;
  std::array<granit::gpu::sampler, 2> filters;
  granit::gpu::bind_group_layout layout;
  granit::gpu::bind_group group;
};
class lighting_request {
  friend class service;
  granit::gpu::device& device_;
  lighting_binding pending_;
  std::array<granit::gpu::texture_view_request, 3> views_;
  std::array<granit::gpu::sampler_request, 2> filters_;
  granit::gpu::bind_group_layout_request layout_;
  granit::gpu::bind_group_request group_;
  bool binding_{}, done_{};
  explicit lighting_request(granit::gpu::device& device) : device_(device) {}

public:
  // 设备须晚于请求销毁。空表示等待，终态只消费一次，销毁未完成请求放弃结果。
  std::optional<granit::rendering::material_result<lighting_binding>> poll();
};
}
