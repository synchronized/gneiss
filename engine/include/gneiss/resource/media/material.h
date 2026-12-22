// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/types.h>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/resource/media/layout.h>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace gneiss {
/// 非比较采样，边缘钳制。缩小和放大使用相同过滤方式。
enum class sampler_filter : std::uint32_t { nearest = 1, linear = 2 };
/// 参数按模板内的 GUID 关联，纹理保存资产身份，设备对象由渲染端持有。
using material_value = std::variant<float, caors::vec4, asset::ref<texture>, sampler_filter>;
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
};
/// 单绘制项的逻辑模板，字段相对于唯一的片元 Uniform 块。所有字符串和值均自持有。
struct material_template {
  asset::ref<shader_archive> shader;
  std::string program;
  std::vector<material_parameter> parameters;
  /// 仅构建产物使用。作者源文件不指定物理绑定。
  std::map<caors::guid, material_binding> bindings{};
};
/// 仅存显式覆盖。删除对应键恢复继承，写入与默认值相同的值仍是覆盖。
struct material {
  asset::ref<material_template> base;
  std::map<caors::guid, material_value> overrides;
};
}
