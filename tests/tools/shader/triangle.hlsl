// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

float4 main(uint id : SV_VertexID) : SV_Position {
  float2 p = float2(id == 1 ? 0.75 : (id == 0 ? -0.75 : 0), id == 2 ? 0.75 : -0.75);
  return float4(p, 0, 1);
}
