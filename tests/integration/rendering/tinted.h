// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/resource/media/material.h>
namespace tinted {
using namespace gneiss;
// 无设备宿主使用的固定测试向量。Forward 设备测试对照 Granit 声明确认身份。
struct standard_ids {
  static constexpr auto base_color = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa01");
  static constexpr auto emission_metallic =
      caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa02");
  static constexpr auto surface_factors =
      caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa03");
};
inline constexpr auto shape_id = caors::guid::literal("4d411ad5-ef4f-4da0-a70d-d9d352c92578");
inline constexpr auto surface_id = caors::guid::literal("dec8574a-a324-498a-9cdc-3ca7b8a754af");
inline constexpr auto detail_map = caors::guid::literal("ab51aadd-af5c-4e6e-a7d0-7be440c1ac50");
inline constexpr auto smooth = caors::guid::literal("cdd44238-c215-4c9a-bdd2-07dcb764e415");
inline constexpr auto albedo = caors::guid::literal("eff0c61e-60df-453d-bfdb-28875210f607");
inline constexpr auto filter = caors::guid::literal("76a4784e-b7ad-4c86-a5fa-a4d88868dd96");
inline constexpr auto green = caors::guid::literal("1b10ed45-e101-4f13-b0ff-18142ba61d4d");
inline constexpr auto pink = caors::guid::literal("b267402b-cd10-4add-90b3-23f38a148574");
inline constexpr auto other_shader = caors::guid::literal("80304a2d-45fa-4e51-a9be-af7389823975");
inline constexpr auto shader = caors::guid::literal("11057bf1-4b66-43bd-90a2-7f001b161485");
inline constexpr auto shared = caors::guid::literal("15874794-f7e7-4755-83ec-f0de43338145");
inline constexpr auto inherited = caors::guid::literal("d3499a8b-80e2-4b04-84dc-fa7be07470dc");
inline constexpr auto surface = caors::guid::literal("5ec87da0-dace-4af4-b65c-7fc3b87d7951");
inline constexpr auto base = caors::guid::literal("209aa3b0-80ff-487a-ae3b-3004f051e279");
inline constexpr auto tint = caors::guid::literal("10f78f5c-cab2-4d87-98f2-ccd38ad53ba9");
inline constexpr auto mask = caors::guid::literal("2a322859-398e-489f-9df5-3e37107c7c1f");
inline constexpr auto gain = caors::guid::literal("2090614a-9996-44a9-8293-4fe6df506067");
inline material_template definition() {
  return {asset::ref<shader_archive>{shader},
          {{"default", "default"}},
          {{mask, "Mask", "maskColor", caors::vec4{1, 0, 1, 1}},
           {gain, "Gain", "gainColor", caors::vec4{1, 1, 1, 1}},
           {tint, "Tint", "baseColor", caors::vec4{0, 1, 0, 1}}}};
}
inline material instance() {
  return {asset::ref<material_template>{base}, {{tint, caors::vec4{1, 1, 1, 1}}}};
}
}
