// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

[[vk::binding(0, 0)]] cbuffer Material {
  float4 color;
  float4 weights[2];
};
float4 main() : SV_Target0 {
  return color * weights[1];
}
