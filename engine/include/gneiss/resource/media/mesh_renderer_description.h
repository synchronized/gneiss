// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/identity/stable_type_id.h>
#include <gneiss/resource/media/material.h>
#include <vector>
namespace gneiss {
/// 网格作者数据。首槽和后续槽按图元顺序排列，只保存资产身份。
struct mesh_renderer_description {
  static constexpr auto component_type =
      caors::stable_type_id::literal("dfd1a24b-c8e4-43b4-8d06-56ebd708387b");
  static constexpr auto schema =
      caors::stable_type_id::literal("aedcd196-537d-4125-935f-bc29228bea58");
  asset::ref<mesh> geometry;
  asset::ref<material> surface;
  std::vector<asset::ref<material>> additional_surfaces{};
};
}
