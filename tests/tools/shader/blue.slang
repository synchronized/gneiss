// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

import palette;

[shader("vertex")]
float4 triangleVertex(uint id : SV_VertexID) : SV_Position {
  float2 p = float2(id == 1 ? 0.75 : (id == 0 ? -0.75 : 0), id == 2 ? 0.75 : -0.75);
  return float4(p, 0, 1);
}

[[vk::binding(0, 0)]] cbuffer Material {
  float4 color;
  float4 weights[2];
};

[shader("fragment")]
float4 triangleFragment() : SV_Target0 {
  return shade(color * weights[1]);
}
