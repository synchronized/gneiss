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
[[vk::binding(3,0)]] Texture2D<float4> metallic_roughness_map;
[[vk::binding(4,0)]] SamplerState metallic_roughness_sampler;
[[vk::binding(5,0)]] Texture2D<float4> normal_map;
[[vk::binding(6,0)]] SamplerState normal_sampler;
[[vk::binding(7,0)]] Texture2D<float4> occlusion_map;
[[vk::binding(8,0)]] SamplerState occlusion_sampler;
[[vk::binding(9,0)]] Texture2D<float4> emission_map;
[[vk::binding(10,0)]] SamplerState emission_sampler;
[shader("fragment")]
float4 fs(float4 point : SV_Position) : SV_Target0 {
    float2 uv = frac(point.xy * 0.01);
    float4 tint = base_color_map.Sample(base_color_sampler, uv) * granit_surface.base_color;
    float2 mr = metallic_roughness_map.Sample(metallic_roughness_sampler, uv).bg;
    float3 n = normal_map.Sample(normal_sampler, uv).xyz * 2.0 - 1.0;
    float ao = occlusion_map.Sample(occlusion_sampler, uv).r * granit_surface.surface_factors.y;
    float3 light = emission_map.Sample(emission_sampler, uv).rgb * granit_surface.emission_metallic.rgb;
    float diffuse = saturate(n.z) * ao * (1.0 - mr.x * granit_surface.emission_metallic.w);
    float specular = 1.0 - mr.y * granit_surface.surface_factors.x;
    return float4(tint.rgb * diffuse + specular * 0.04 + light, tint.a);
}
