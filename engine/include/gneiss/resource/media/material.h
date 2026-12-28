// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/types.h>
#include <compare>
#include <cstddef>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/resource/media/layout.h>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gneiss {
/// 非比较采样的过滤方式。
enum class sampler_filter : std::uint32_t { nearest = 1, linear = 2 };
enum class sampler_address : std::uint32_t { clamp_to_edge = 1, repeat = 2, mirror_repeat = 3 };
/// 二维纹理的独立过滤与寻址。默认最近点采样、边缘钳制，不持有设备资源。
struct sampler_desc {
  sampler_filter min_filter{sampler_filter::nearest}, mag_filter{sampler_filter::nearest},
      mip_filter{sampler_filter::nearest};
  sampler_address address_u{sampler_address::clamp_to_edge},
      address_v{sampler_address::clamp_to_edge};
  /// 只读取基础级，仍分别使用放大与缩小过滤。
  bool base_level_only{};
  constexpr auto operator<=>(const sampler_desc&) const = default;
  [[nodiscard]] constexpr bool valid() const noexcept {
    auto filter = [](sampler_filter f) {
      return f == sampler_filter::nearest || f == sampler_filter::linear;
    };
    auto address = [](sampler_address a) {
      return a >= sampler_address::clamp_to_edge && a <= sampler_address::mirror_repeat;
    };
    return (!base_level_only || mip_filter == sampler_filter::nearest) && filter(min_filter) &&
           filter(mag_filter) && filter(mip_filter) && address(address_u) && address(address_v);
  }
  /// 兼容原有单一过滤方式的钳制采样。
  [[nodiscard]] static constexpr sampler_desc uniform(sampler_filter mode) noexcept {
    return {mode, mode, mode};
  }
};
/// 参数按模板内的 GUID 关联，纹理保存资产身份，设备对象由渲染端持有。
using material_value = std::variant<float, caors::vec4, asset::ref<texture>, sampler_desc>;
/// 公开名可省略，字段路径独立于公开名，不用字段名替代参数身份。
struct material_parameter {
  caors::guid id;
  std::optional<std::string> name;
  std::string field;
  material_value initial;
};
/// Cooker 生成的同组资源绑定号，分别对应两种目标反射。
struct material_binding {
  std::uint32_t spirv{}, wgsl{};
  bool operator==(const material_binding&) const = default;
};
/// 深度比较已启用时需要深度附件。枚举值用于 AF05 存档。
enum class depth_compare : std::uint32_t {
  disabled = 0,
  never = 1,
  less = 2,
  equal = 3,
  less_equal = 4,
  greater = 5,
  not_equal = 6,
  greater_equal = 7,
  always = 8
};
enum class color_blend : std::uint32_t { replace = 0, source_over = 1, premultiplied_over = 2 };
/// 按画面中的正面绕序判断剔除，镜像变换由调用方选择对应绘制项。
enum class face_culling : std::uint32_t { none, front, back };
enum class front_winding : std::uint32_t { counter_clockwise, clockwise };
/// 光栅偏移要求深度比较。非零钳制还要求设备支持。
struct material_raster {
  face_culling cull{};
  front_winding front{};
  std::int32_t constant{};
  float slope{}, clamp{};
  bool operator==(const material_raster&) const = default;
};
/// 单个颜色绘制项的固定状态。混合绘制只读深度，预乘模式由程序输出预乘颜色。
struct material_state {
  depth_compare depth{};
  bool write_depth{};
  color_blend blend{};
  material_raster raster{};
  [[nodiscard]] constexpr bool valid() const noexcept {
    constexpr auto max = std::numeric_limits<float>::max();
    return raster.cull <= face_culling::back && raster.front <= front_winding::clockwise &&
           raster.slope >= -max && raster.slope <= max && raster.clamp >= -max &&
           raster.clamp <= max &&
           (depth != depth_compare::disabled ||
            (raster.constant == 0 && raster.slope == 0 && raster.clamp == 0)) &&
           depth <= depth_compare::always && blend <= color_blend::premultiplied_over &&
           (!write_depth || (depth != depth_compare::disabled && blend == color_blend::replace));
  }
  bool operator==(const material_state&) const = default;
};
/// 绘制项按值保存，程序键仅在所属 Shader 内有效。
struct material_pass {
  std::string usage, program;
  /// 空引用继承模板 Shader。局部字段只关联没有公共字段的参数。
  asset::ref<shader_archive> shader{};
  std::map<caors::guid, std::string> fields{};
  /// 仅由 Cooker 写入该绘制项的目标绑定。
  std::map<caors::guid, material_binding> bindings{};
  material_state state{};
  /// 材质提供的离线逻辑值，按 Feature GUID 索引。缺省值由 Cook 补齐。
  std::map<caors::guid, std::uint32_t> features{};
  /// Cook 生成的精确选择键，随绘制项持有。源材质不得提供。
  std::vector<std::byte> selection{};
  /// 离线 Feature GUID 到标量参数 GUID 的显式关联，不能同时提供固定值。
  std::map<caors::guid, caors::guid> feature_parameters{};
  /// Cook 按关联中的 Feature GUID 顺序记录完整参数组合及对应的选择键。
  std::map<std::vector<std::uint32_t>, std::vector<std::byte>> selections{};
  [[nodiscard]] std::string_view path(const material_parameter& parameter) const {
    if (!parameter.field.empty())
      return parameter.field;
    auto it = fields.find(parameter.id);
    return it == fields.end() ? std::string_view{} : std::string_view{it->second};
  }
  bool operator==(const material_pass&) const = default;
};
enum class pass_selection { unique, ordered };
/// 绘制项共享逻辑参数。所有字符串和值均自持有。
struct material_template {
  asset::ref<shader_archive> shader;
  std::vector<material_pass> passes;
  std::vector<material_parameter> parameters;
  [[nodiscard]] asset::ref<shader_archive> shader_for(const material_pass& pass) const {
    return pass.shader.empty() ? shader : pass.shader;
  }
  /// 位置仅适用于当前模板版本。缺项或默认模式下有歧义时返回空。
  [[nodiscard]] std::vector<std::size_t>
  select(std::string_view usage, pass_selection mode = pass_selection::unique) const {
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < passes.size(); ++i)
      if (passes[i].usage == usage) {
        if (mode == pass_selection::unique && !result.empty())
          return {};
        result.push_back(i);
      }
    return result;
  }
};
/// 标准 Forward 的透明度策略，遮罩使用基础色因子和基础色贴图的透明度。
enum class surface_alpha : std::uint32_t { opaque, mask, blend };
/// 标准表面的面向策略，默认保留原有光栅状态。
enum class surface_sides : std::uint32_t { unchanged, single_sided, double_sided };
/// 贴图槽使用的 UV 集及变换。先缩放，再绕原点旋转（弧度），最后平移。
struct texture_uv {
  std::uint32_t set{};
  caors::vec2 offset{0.f}, scale{1.f};
  float rotation{};
  bool operator==(const texture_uv&) const = default;
};
/// 仅存显式覆盖。删除对应键恢复继承，写入与默认值相同的值仍是覆盖。
struct material {
  asset::ref<material_template> base;
  std::map<caors::guid, material_value> overrides;
  surface_alpha alpha{surface_alpha::opaque};
  surface_sides sides{};
  std::map<caors::guid, texture_uv> coordinates{};
};
}
