// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "granit/standard/slang/surface.slangh"

// 提供标准表面布局及预览入口。Forward 光照由 Granit 的标准管线完成。
[shader("vertex")]
float4 vs(uint index : SV_VertexID) : SV_Position {
    float2 uv = float2((index << 1) & 2, index & 2);
    return float4(uv * 2.0 - 1.0, 0.0, 1.0);
}
[[vk::binding(1,0)]] Texture2D<float4> base_color_map;
[[vk::binding(2,0)]] SamplerState base_color_sampler;
[shader("fragment")]
float4 fs(float4 point : SV_Position) : SV_Target0 {
    float4 tint = base_color_map.Sample(base_color_sampler, frac(point.xy * 0.01));
    return float4(tint.rgb * granit_surface.base_color.rgb * granit_surface.surface_factors.y
                  + granit_surface.emission_metallic.rgb, tint.a * granit_surface.base_color.a);
}
