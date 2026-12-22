// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "gneiss/lighting.slangh"
[shader("vertex")]
float4 vs(uint id : SV_VertexID) : SV_Position {
  return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1);
}
[shader("fragment")]
float4 fs(float4 p : SV_Position) : SV_Target0 {
  float3 n = float3(0, 0, 1);
  float3 rgb = gneiss_lighting(float3(0.5, 0.5, p.x < 32 ? 0 : 1), n, n, n,
      1, float3(0.5, 0.5, p.y < 32 ? 0.25 : 0.75), 1, 1, 0, float2(1,0), 0);
  return float4(rgb, 1);
}
